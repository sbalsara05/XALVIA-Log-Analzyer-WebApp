/*
 * t0_t10_detect.c
 *
 * See t0_t10_detect.h for the overall design/background.
 *
 * This rewrite follows the user-supplied Python reference implementation
 * (a `log` class from an analysis notebook) as closely as the firmware's
 * RAM budget allows. Where the Python and the method_review.md prose
 * summary disagreed, the Python wins - it's the actual working
 * implementation. Key corrections vs. the first draft of this file:
 *
 *   - drop_point used downstream is (diff index + 1), not the diff index
 *     itself (see _pattern_finding: self._find_peaks(drop_point + 1, ...)).
 *   - find_peak()'s stop condition needs a third vote category
 *     ("peak_count": neighbors LOWER than the current point) compared
 *     against a rolling, up-to-50-entry running average - not just the
 *     left/right vote margin.
 *   - find_peak() only counts votes for neighbors that are > drop_point
 *     (points at/before drop_point are excluded from voting entirely).
 *   - find_peak() returns drop_point directly (not "the point before the
 *     last skip") when the walk reaches drop_point.
 *   - The peak-consensus left/right split compares (sample - drop_point)
 *     against half the *vote-index spread* (max-min of the tally keys),
 *     not half of (min+max).
 *   - ROI widening tries 2000 then 4000 samples (not 1000 then 3000).
 *   - Smoothing window is +/-10 samples (pandas rolling window=21,
 *     center=True), not +/-5.
 *   - Weighted T0 average truncates (matches Python's .astype(int)),
 *     rather than rounding to nearest.
 *   - knee_bend() operates on RAW samples and on TIME (sample_index /
 *     sample_rate), not smoothed data / raw sample index, and finds its
 *     own global-max "drop point" independently of the caller's. See the
 *     header comment for the one deliberate deviation here (RAM-limited
 *     to the first 100 s, vs. the Python's whole-test search).
 *
 * --- 2026-09-25 update: ported the user's revised Python reference
 * (log-c7d9b246.py + voting.py), which reworked the peak-consensus and
 * knee-bend steps. Changes vs. the first port above:
 *
 *   - _find_drop() is now general-purpose (threshold, start, end, first),
 *     not a single hard-coded search - see find_drop() below. The old
 *     find_drop_point() is now a thin wrapper around it.
 *   - knee_bend() is COMPLETELY DIFFERENT: no more geometric max-distance-
 *     from-chord search over raw data. It now just calls the same
 *     find_drop() twice, on the SMOOTHED series, to find where the steep
 *     initial drop tapers off. The RAM-window deviation noted above no
 *     longer applies - this version only ever looks at the already-in-RAM
 *     smoothed window, same as everything else in this file.
 *   - _find_peak() is now called with threshold=3 (was the function's
 *     unused default of 5), gained a max_index=5900 hard stop, and its
 *     oscillation-history window grew from a fixed 2 entries to a rolling
 *     window sized int(50/skip) - see PEAK_XK_HISTORY_CAP's comment for
 *     why this port treats that as an intentional bound rather than
 *     literally reproducing the Python's one-shot eviction quirk (which
 *     would otherwise grow that list to up to 10,000 entries).
 *   - Peak-consensus voting (_find_peaks) was refactored around a Vote
 *     helper class in Python; ported here as the same three steps
 *     (tally / split / eliminate) but with real semantic changes: the
 *     knee-bend substitution now happens every ROI-widening iteration
 *     instead of once after the loop; the left/right split point changed
 *     from "relative to drop_point" to the plain midpoint of the
 *     surviving sample values; and the losing side is now only eliminated
 *     if the loop reached a decisive split, otherwise every surviving
 *     vote from the last iteration is kept. See run_peak_consensus()'s
 *     header comment for the full detail.
 *   - NOT ported: the new calculate_TValues() guards that reject a T0 if
 *     T3 or T6 come back higher than T0. Those need actual T3/T6 values,
 *     which this firmware doesn't compute (only T0 and T10 are read back -
 *     see the header's "T8/T9 dropped" note) - would need two more
 *     read_t10_from_log()-style flash reads to add. Flag it if you want
 *     that guard added too.
 */

#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include "t0_t10_detect.h"
#include "Xaliva_UI_main.h"          /* deviceid_data, optical_value_ledoff */
#include "STM32Communication/stm_uart_comm.h"  /* hiRezData_SampleFrequency */

/* =========================================================
 *                      TUNABLES (per the Python reference)
 * ========================================================= */
#define DROP_DIFF_THRESHOLD          8      /* diff < -8 flags a drop (_find_drop(8)) */
#define SMOOTH_WINDOW_HALF           10     /* pandas rolling(window=21, center=True) => +/-10 */

#define PEAK_SAMPLE_POINTS           10     /* sample_points=10 */
#define PEAK_WINDOW_HALF             200    /* find_peak default window_half=200 */
#define PEAK_SKIP                    3      /* find_peak default skip=3 */
#define PEAK_VOTE_THRESHOLD          3      /* _find_peaks now calls _find_peak(x, drop_point,
                                                threshold=3) explicitly - was the function's own
                                                unused default of 5 before this revision. This
                                                firmware only ever calls find_peak() the one way
                                                _find_peaks does, so the macro just tracks that. */
#define PEAK_MAX_ITERATIONS          10000  /* find_peak default iterations=10000 */
#define PEAK_HISTORY_MAX             50     /* prev_peak: "if len(prev_peak) == 50: pop(0)" */
#define PEAK_MAX_INDEX               5900   /* new: find_peak default max_index=5900 - hard stop
                                                so the hill-climb can't walk past (approximately)
                                                the end of the RAM capture window */

/* prev_xk history cap: the Python reference's own eviction condition
 * ("if len(prev_peak) == int(50/skip): prev_xk.pop(0)") only actually
 * fires ONCE in practice, at iteration int(50/skip), because prev_peak's
 * length only equals that exact value for a single iteration on its way
 * up to ITS OWN cap of 50 - after that, prev_xk is never trimmed again
 * and would grow to up to PEAK_MAX_ITERATIONS (10000) entries, which
 * isn't something this hardware can size a buffer for. The int(50/skip)
 * sizing strongly suggests a genuine rolling window was intended (mirroring
 * prev_peak's own cap-of-50 pattern), so this port uses int(50/skip) as an
 * actual, continuously-enforced ring-buffer capacity instead of
 * reproducing the one-shot eviction literally. */
#define PEAK_XK_HISTORY_CAP          (PEAK_HISTORY_MAX / PEAK_SKIP)

#define ROI_STEP_SAMPLES             2000   /* _find_peaks(..., roi_step=2000, ...) */
#define ROI_STOP_LIMIT_SAMPLES       3000   /* while ... and roi_size <= 3000 */

/* =========================================================
 *                      T0 CAPTURE BUFFER (RAM)
 * ========================================================= */
static uint16_t s_raw[T0_CAPTURE_WINDOW_SAMPLES];
static float    s_smooth[T0_CAPTURE_WINDOW_SAMPLES];
static uint32_t s_count            = 0;   /* samples actually stored (capped at window size) */
static uint32_t s_total_seen       = 0;   /* running count of ALL samples streamed this run,
                                              used only to bounds-check the T10 request -
                                              NOT capped, no extra RAM cost */

/* Byte offset, in the flash log file, of the START of the first REGULAR
 * (post-burst) hi-rez line. read_t10_from_log() needs this because the
 * hi-rez burst line is NOT at the start of the file - dozens of earlier
 * lines (POST, motor homing, cartridge check, calibration echoes, etc.)
 * precede it. Assuming the burst starts at file offset 0 (the original
 * bug here) made every T10 file-seek land somewhere in that unrelated
 * prefix instead of the real sample data, producing values like 34612
 * with nothing in the real curve anywhere near that magnitude. Captured
 * once per test via ftell() on the very first t0_capture_feed() call
 * (which runs right after log_data_full() has just finished writing the
 * burst line, including its trailing '\n' - so ftell() at that point is
 * exactly the start of the next line). */
static long s_regular_start_offset = -1;

extern FILE *hirez_packet; /* main/spiFlashModule/filesystemModule.c - the open hi-rez log write handle */

void t0_capture_init(void)
{
    s_count              = 0;
    s_total_seen         = 0;
    s_regular_start_offset = -1;
}

void t0_capture_feed(const uint8_t *data, uint16_t size)
{
    if (s_total_seen == 0 && hirez_packet != NULL)
    {
        /* First sample-bearing packet of this test - by this point
         * log_data_full() has already written the burst line (this is
         * called right after it, same call site), so ftell() here is
         * the exact start-of-file-offset of the first regular line. */
        s_regular_start_offset = ftell(hirez_packet);
    }

    /* `size` is the FULL received packet: 14-byte header + payload +
     * CRC32CHECKSUMSIZE (4) trailer - see parse_command_response_data()'s
     * own length check ("size < sizeof(stm32hdr_t) + CRC32CHECKSUMSIZE").
     * Not subtracting the trailing 4 CRC bytes here was treating them as
     * 2 extra fake "samples" at the end of every single packet, which
     * silently drifted the whole capture out of alignment with the real
     * sample stream (confirmed against a real log: the CRC bytes of the
     * 48th regular packet were landing in s_raw as bogus samples 1669 /
     * 21806, which is what find_drop_point() was tripping over instead
     * of the real drop near the start of the run). */
    if (data == NULL || size <= (uint16_t)(14 + CRC32CHECKSUMSIZE))
    {
        return; /* header-only / malformed packet, nothing to mirror */
    }

    uint16_t payload_bytes  = size - 14 - CRC32CHECKSUMSIZE;
    uint16_t sample_count   = payload_bytes / 2;

    for (uint16_t i = 0; i < sample_count; i++)
    {
        uint16_t byte_off = 14 + (i * 2);
        uint16_t sample   = (uint16_t)((data[byte_off + 1] << 8) | data[byte_off]); /* little-endian */

        if (s_count < T0_CAPTURE_WINDOW_SAMPLES)
        {
            s_raw[s_count] = sample;
            s_count++;
        }
        s_total_seen++;
    }
}

/* =========================================================
 *                      SMOOTHING
 * ========================================================= */

/* Centered rolling mean, +/-SMOOTH_WINDOW_HALF (pandas rolling(window=21,
 * center=True, min_periods=1)). At the edges, the window is clipped to
 * whatever samples are available (min_periods=1). */
static void smooth_series(const uint16_t *raw, uint32_t n, float *out)
{
    for (uint32_t i = 0; i < n; i++)
    {
        uint32_t lo = (i >= SMOOTH_WINDOW_HALF) ? (i - SMOOTH_WINDOW_HALF) : 0;
        uint32_t hi = ((i + SMOOTH_WINDOW_HALF) < (n - 1)) ? (i + SMOOTH_WINDOW_HALF) : (n - 1);

        uint32_t sum = 0;
        uint32_t cnt = 0;
        for (uint32_t j = lo; j <= hi; j++)
        {
            sum += raw[j];
            cnt++;
        }
        out[i] = (cnt > 0) ? ((float)sum / (float)cnt) : (float)raw[i];
    }
}

/* =========================================================
 *                      DROP POINT
 * ========================================================= */

/* _find_drop(threshold, start=None, end=None, first=False): derivative =
 * diff(smooth_data); drop_points = where(derivative < -threshold); then
 * optionally filtered to indices >= start and/or <= end; returns the
 * first (smallest) or last (largest) surviving index. Returns false if
 * nothing qualifies (Python returns None).
 *
 * `start`/`end` use -1 as the "None" sentinel (no bound), since diff
 * indices are otherwise always >= 0. */
static bool find_drop(const float *smooth, uint32_t n, float threshold,
                       int64_t start, int64_t end, bool first,
                       uint32_t *out_index)
{
    bool     found  = false;
    uint32_t result = 0;

    if (n < 2) return false;

    for (uint32_t i = 0; i + 1 < n; i++)
    {
        if (start >= 0 && (int64_t)i < start) continue;
        if (end   >= 0 && (int64_t)i > end)   continue;

        float diff = smooth[i + 1] - smooth[i];
        if (diff < -threshold)
        {
            if (first)
            {
                *out_index = i;
                return true;
            }
            result = i;   /* keep overwriting - last qualifying index wins */
            found  = true;
        }
    }

    if (found) *out_index = result;
    return found;
}

/* _find_drop(8, end=6000) - the initial steep-drop search, used both to
 * seed the peak search (_pattern_finding) and as the first stage of the
 * knee_bend() fallback below.
 *
 * NOTE: this returns the raw diff index. The caller must add 1 before
 * using it as "drop_point" downstream - see _pattern_finding's
 * `self._find_peaks(drop_point + 1, ...)`. */
static bool find_drop_point(const float *smooth, uint32_t n, uint32_t *out_diff_index)
{
    return find_drop(smooth, n, (float)DROP_DIFF_THRESHOLD, -1, (int64_t)T0_DROP_SEARCH_LIMIT, false, out_diff_index);
}

/* =========================================================
 *                      FIND PEAK
 * ========================================================= */

/* Single-start hill-climb with oscillation + peak-history stabilization
 * checks, per the updated Python _find_peak(). Returns the resolved
 * sample index.
 *
 * Two behavioral changes vs. the first port of this function:
 *   - the stop condition now compares peak_count against the MAX of the
 *     rolling history (was the average). Because peak_count is pushed
 *     into that history BEFORE the check (matching Python's
 *     append-then-check order), the just-added value is always included
 *     in the set being maxed - so "peak_count > max(history)" can never
 *     actually be true. This is ported literally, bug and all: it means
 *     find_peak() now effectively always resolves via the oscillation
 *     check or the iteration/index bounds below, not this branch.
 *   - oscillation detection now checks against a rolling window of the
 *     last PEAK_XK_HISTORY_CAP visited points (see that macro's comment)
 *     instead of just the last 2, and on a hit now returns the highest-
 *     valued point from that window (+1) instead of the current
 *     (possibly-still-oscillating) point. */
static uint32_t find_peak(const float *smooth, uint32_t n, uint32_t drop_point, uint32_t start_x)
{
    uint32_t prev_xk[PEAK_XK_HISTORY_CAP];
    uint32_t xk_count = 0;
    uint32_t xk_head  = 0;

    float    peak_hist[PEAK_HISTORY_MAX];
    uint32_t hist_count = 0;
    uint32_t hist_head  = 0;

    uint32_t xk = start_x;

    for (uint32_t iter = 0; iter < PEAK_MAX_ITERATIONS; iter++)
    {
        uint32_t left = 0, right = 0, peak_count = 0;
        float    current = smooth[xk];

        for (int32_t offset = -(int32_t)PEAK_WINDOW_HALF; offset < (int32_t)PEAK_WINDOW_HALF; offset++)
        {
            int64_t idx = (int64_t)xk + offset;

            if (idx <= (int64_t)drop_point) continue;      /* Python: if xk+offset > drop_point */
            if (idx < 0 || idx >= (int64_t)n) continue;     /* bounds safety (not present in Python) */

            float neighbor = smooth[idx];

            if (neighbor > current && offset < 0)      left++;
            else if (neighbor > current && offset > 0) right++;
            else if (neighbor < current)               peak_count++;
        }

        /* push peak_count into the rolling (cap 50) history BEFORE the
         * stop check, matching Python's append-then-check order (see the
         * function comment above re: this making the check unreachable) */
        if (hist_count < PEAK_HISTORY_MAX)
        {
            peak_hist[hist_count] = (float)peak_count;
            hist_count++;
        }
        else
        {
            peak_hist[hist_head] = (float)peak_count;
            hist_head = (hist_head + 1) % PEAK_HISTORY_MAX;
        }
        float hist_max = peak_hist[0];
        for (uint32_t h = 1; h < hist_count; h++)
        {
            if (peak_hist[h] > hist_max) hist_max = peak_hist[h];
        }

        uint32_t vote_diff = (left > right) ? (left - right) : (right - left);

        if (vote_diff < PEAK_VOTE_THRESHOLD && (float)peak_count > hist_max)
        {
            return xk;
        }

        bool     in_history = false;
        for (uint32_t h = 0; h < xk_count; h++)
        {
            if (prev_xk[h] == xk) { in_history = true; break; }
        }
        if (in_history)
        {
            float    max_val = 0.0f; /* Python: max_val, xf = 0, 0 */
            uint32_t xf      = 0;
            for (uint32_t h = 0; h < xk_count; h++)
            {
                if (smooth[prev_xk[h]] > max_val)
                {
                    max_val = smooth[prev_xk[h]];
                    xf      = prev_xk[h];
                }
            }
            return xf + 1;
        }

        /* rolling PEAK_XK_HISTORY_CAP-entry oscillation history */
        if (xk_count < PEAK_XK_HISTORY_CAP)
        {
            prev_xk[xk_count] = xk;
            xk_count++;
        }
        else
        {
            prev_xk[xk_head] = xk;
            xk_head = (xk_head + 1) % PEAK_XK_HISTORY_CAP;
        }

        if (right > left) xk = xk + PEAK_SKIP;
        else               xk = (xk > PEAK_SKIP) ? (xk - PEAK_SKIP) : 0;

        if (xk <= drop_point)
        {
            return drop_point; /* Python returns drop_point directly here */
        }
        if (xk >= PEAK_MAX_INDEX) return PEAK_MAX_INDEX;
        if (xk >= n) xk = n - 1; /* bounds safety (not present in Python) */
    }

    return xk; /* iterations ran out */
}

/* =========================================================
 *                      KNEE BEND (fallback)
 * ========================================================= */

/* Rewritten per the updated Python reference: knee_bend() is no longer a
 * geometric "max distance from chord" search over raw data. It now just
 * reuses find_drop() twice, entirely on the SMOOTHED series:
 *   1. the same steep-drop search used to seed the whole T0 search
 *      (find_drop(8, end=6000)) - this should normally reproduce the same
 *      location run_peak_consensus() already started from;
 *   2. from that point, the LAST index (within the same 0..6000 window)
 *      where the derivative is still below -1 - i.e. "where the steep
 *      drop tapers off", rather than a max-curvature/elbow point.
 * Returns false (no substitution) if either stage finds nothing, matching
 * Python's `if knee:` guard (None is falsy there). Since this now only
 * looks at data already held in the smoothed capture window, the earlier
 * "RAM-limited to 100 s" deviation noted in the header no longer applies. */
static bool knee_bend(const float *smooth, uint32_t n, uint32_t *out_index)
{
    uint32_t drop;
    if (!find_drop(smooth, n, (float)DROP_DIFF_THRESHOLD, -1, (int64_t)T0_DROP_SEARCH_LIMIT, false, &drop))
    {
        return false;
    }
    return find_drop(smooth, n, 1.0f, (int64_t)drop, (int64_t)T0_DROP_SEARCH_LIMIT, false, out_index);
}

/* =========================================================
 *                      PEAK-CONSENSUS VOTING (T0 selection)
 * ========================================================= */

typedef struct
{
    uint32_t sample;
    uint32_t votes;
} tally_entry_t;

/* Mirrors the updated Python _find_peaks(), which now delegates vote
 * tallying/splitting to a small `Vote` helper class (add_votes /
 * threshold_split / eliminate_losing_side) instead of doing it all
 * inline. There's no reusable "Vote object" here - the same three steps
 * are just laid out as clearly separated blocks below - but the
 * SEMANTICS changed along with that refactor, and those changes are what
 * this port follows:
 *
 *   - the knee-bend substitution (any surviving vote sitting exactly on
 *     drop_point gets replaced) now happens INSIDE the ROI-widening loop,
 *     before the split, on every iteration - not once, after the loop,
 *     as before. It also now overwrites rather than merges: if the knee
 *     index already has its own tally entry, that entry's vote count is
 *     clobbered with drop_point's count (Python: `peaks.votes[knee] =
 *     peaks.votes.pop(drop_point)` is a plain dict assignment, not a
 *     merge) - ported literally.
 *   - the left/right split point changed from "(sample - drop_point) vs.
 *     half the vote-index spread" to a plain absolute midpoint of the
 *     surviving sample values themselves, "(min(sample)+max(sample))/2" -
 *     Vote.threshold_split() compares each sample directly against that
 *     midpoint (an exact tie casts no vote).
 *   - the losing side is now only eliminated if the ROI-widening loop
 *     actually reached a decisive split (diff >= 0.4*sample_points); if
 *     it maxed out roi_size without ever reaching that margin, ALL
 *     surviving votes from the last iteration are kept and averaged as-is
 *     (previously elimination ran unconditionally either way).
 *
 * Tries roi_size = 2000, then 4000 (matching Python's roi_step=2000).
 * Returns true and fills *out_index / *out_value on success. */
static bool run_peak_consensus(const float *smooth, uint32_t n,
                                uint32_t drop_point, uint32_t *out_index, float *out_value)
{
    tally_entry_t tally[PEAK_SAMPLE_POINTS];
    int           tally_n = 0;
    uint32_t      roi_size = 0;
    float         diff = 0.0f;
    float         mid_point = 0.0f;
    uint32_t      left_votes = 0, right_votes = 0;

    do
    {
        roi_size += ROI_STEP_SAMPLES;

        uint32_t roi_last = drop_point + roi_size - 1; /* linspace(drop_point, drop_point+roi_size-1, ...) */
        if (roi_last >= n) roi_last = (n > 0) ? (n - 1) : 0;
        if (roi_last <= drop_point) return false; /* not enough data left */

        uint32_t span = roi_last - drop_point;

        /* --- tally (Vote.add_votes) --- */
        tally_n = 0;
        for (int p = 0; p < PEAK_SAMPLE_POINTS; p++)
        {
            uint32_t start_x = drop_point + (uint32_t)(((double)p * (double)span) / (double)(PEAK_SAMPLE_POINTS - 1));
            if (start_x >= n) start_x = n - 1;

            uint32_t peak = find_peak(smooth, n, drop_point, start_x);

            bool merged = false;
            for (int t = 0; t < tally_n; t++)
            {
                if (tally[t].sample == peak) { tally[t].votes++; merged = true; break; }
            }
            if (!merged && tally_n < PEAK_SAMPLE_POINTS)
            {
                tally[tally_n].sample = peak;
                tally[tally_n].votes  = 1;
                tally_n++;
            }
        }

        if (tally_n == 0) return false;

        /* --- knee-bend substitution, every iteration, before the split --- */
        for (int t = 0; t < tally_n; t++)
        {
            if (tally[t].sample == drop_point)
            {
                uint32_t knee;
                if (knee_bend(smooth, n, &knee))
                {
                    bool knee_exists = false;
                    for (int u = 0; u < tally_n; u++)
                    {
                        if (u != t && tally[u].sample == knee)
                        {
                            tally[u].votes = tally[t].votes; /* overwrite, not merge - see fn comment */
                            knee_exists = true;
                            break;
                        }
                    }
                    if (knee_exists)
                    {
                        for (int u = t; u < tally_n - 1; u++) tally[u] = tally[u + 1];
                        tally_n--;
                    }
                    else
                    {
                        tally[t].sample = knee;
                    }
                }
                break; /* at most one entry can ever sit at drop_point */
            }
        }

        /* --- split (Vote.threshold_split) --- */
        uint32_t min_s = tally[0].sample, max_s = tally[0].sample;
        for (int t = 1; t < tally_n; t++)
        {
            if (tally[t].sample < min_s) min_s = tally[t].sample;
            if (tally[t].sample > max_s) max_s = tally[t].sample;
        }
        mid_point = ((float)min_s + (float)max_s) / 2.0f;

        left_votes = 0; right_votes = 0;
        for (int t = 0; t < tally_n; t++)
        {
            float sample_f = (float)tally[t].sample;
            if (sample_f > mid_point)      right_votes += tally[t].votes;
            else if (sample_f < mid_point) left_votes  += tally[t].votes;
            /* exactly-equal casts no vote, matching Vote.threshold_split() */
        }

        diff = (float)((left_votes > right_votes) ? (left_votes - right_votes) : (right_votes - left_votes));

    } while (diff < (0.4f * (float)PEAK_SAMPLE_POINTS) && roi_size <= ROI_STOP_LIMIT_SAMPLES);

    /* --- eliminate_losing_side, only if the loop actually converged --- */
    tally_entry_t kept[PEAK_SAMPLE_POINTS];
    int           kept_n;

    if (diff >= (0.4f * (float)PEAK_SAMPLE_POINTS))
    {
        /* winner = -1 (left) only if left strictly beat right; ties go to
         * right, matching Vote.threshold_split()'s `-1 if left>right else 1`. */
        bool winner_left = (left_votes > right_votes);

        kept_n = 0;
        for (int t = 0; t < tally_n; t++)
        {
            float sample_f = (float)tally[t].sample;
            bool  drop_it  = winner_left ? (sample_f > mid_point) : (sample_f < mid_point);
            if (!drop_it) kept[kept_n++] = tally[t];
        }
    }
    else
    {
        /* ROI-widening maxed out without a decisive split - keep every
         * surviving vote from the last iteration as-is (no elimination). */
        kept_n = tally_n;
        memcpy(kept, tally, sizeof(tally_entry_t) * (size_t)tally_n);
    }
    if (kept_n == 0) return false;

    /* --- weighted average of sample # and value, truncated (Python's
     * np.average(...).astype(int)) --- */
    uint64_t wsum_sample = 0;
    double   wsum_value  = 0.0;
    uint32_t wsum_votes  = 0;

    for (int t = 0; t < kept_n; t++)
    {
        wsum_sample += (uint64_t)kept[t].sample * kept[t].votes;
        wsum_value  += (double)smooth[kept[t].sample] * (double)kept[t].votes;
        wsum_votes  += kept[t].votes;
    }
    if (wsum_votes == 0) return false;

    *out_index = (uint32_t)(wsum_sample / wsum_votes); /* truncation, not rounding */
    *out_value = (float)(wsum_value / (double)wsum_votes);

    return true;
}

/* =========================================================
 *                      T10 LOOKUP (flash log re-read)
 * ========================================================= */

/* Every packet is logged by log_data_full() as: 2*size hex chars + '\n',
 * where size = 14-byte header + payload. During hi-rez streaming the
 * first packet's payload is hiRezData_SampleFrequency*10*2 bytes (the
 * initial ~10s burst) and every packet after that is a regular
 * hiRezData_SampleFrequency*2-byte (1s) packet - see stm_uart_comm.c,
 * the CMD_MOTOR_FULL / Status_data==3 branch. Packet framing is regular
 * (confirmed), so the byte offset of any sample index can be computed
 * directly, without a sidecar index.
 *
 * The Python only takes a single sample from its already-fully-smoothed
 * series for each T-value (self.smooth_data[index], no extra averaging at
 * read time). Since we don't keep the full series smoothed in RAM, this
 * reads back a +/-SMOOTH_WINDOW_HALF window and averages it as a proxy
 * for "the same 21-sample smoothing applied locally". */
static bool read_t10_from_log(uint16_t testid, uint32_t t10_index, float *out_value)
{
    if (hiRezData_SampleFrequency == 0) return false;

    /* s_regular_start_offset (captured in t0_capture_feed(), see its
     * definition above) is the file offset of the first REGULAR line -
     * i.e. everything below is relative to that, NOT to file offset 0.
     * The burst line is not at the start of the file: dozens of earlier
     * log lines (POST, motor homing, cartridge check, calibration
     * echoes, etc.) precede it. Assuming line_start_offset=0 meant the
     * burst case here silently landed inside that unrelated prefix data
     * instead, and - since a negative t10_index< burst_samples value is
     * essentially never seen in practice - it was the regular-packet
     * case (still offset from the wrong zero point via burst_line_chars)
     * that was actually hit, producing samples that don't exist in the
     * real curve at all (e.g. 34612 when nothing in the whole test ever
     * exceeded ~17000). */
    if (s_regular_start_offset < 0) return false;

    /* Each logged line is header(14) + payload + CRC32CHECKSUMSIZE(4)
     * bytes, hex-encoded (x2 chars/byte) plus a trailing '\n'. Forgetting
     * the CRC trailer here under-counts every line's length by 8 hex
     * chars, which misaligns the seek offset for every regular-packet
     * line after the first - same class of bug as t0_capture_feed()'s
     * CRC miscount above. */
    uint32_t burst_samples        = hiRezData_SampleFrequency * 10;
    uint32_t burst_payload_bytes  = burst_samples * 2;
    uint32_t burst_line_chars     = (14 + burst_payload_bytes + CRC32CHECKSUMSIZE) * 2 + 1; /* +1 = trailing '\n' */

    uint32_t regular_samples       = hiRezData_SampleFrequency;
    uint32_t regular_payload_bytes = regular_samples * 2;
    uint32_t regular_line_chars    = (14 + regular_payload_bytes + CRC32CHECKSUMSIZE) * 2 + 1;

    long     line_start_offset;
    uint32_t sample_within_line;
    uint32_t line_samples;

    if (t10_index < burst_samples)
    {
        line_start_offset  = s_regular_start_offset - (long)burst_line_chars;
        sample_within_line = t10_index;
        line_samples        = burst_samples;
    }
    else
    {
        uint32_t after_burst = t10_index - burst_samples;
        uint32_t line_index   = after_burst / regular_samples;
        sample_within_line    = after_burst % regular_samples;
        line_start_offset     = s_regular_start_offset + (long)line_index * (long)regular_line_chars;
        line_samples           = regular_samples;
    }

    uint32_t half    = SMOOTH_WINDOW_HALF;
    uint32_t win_lo  = (sample_within_line >= half) ? (sample_within_line - half) : 0;
    uint32_t win_hi  = ((sample_within_line + half) < (line_samples - 1)) ? (sample_within_line + half) : (line_samples - 1);
    uint32_t win_count = win_hi - win_lo + 1;

    long   header_hex_chars = 14 * 2;
    long   read_char_offset = line_start_offset + header_hex_chars + (long)win_lo * 4;
    size_t read_char_count  = (size_t)win_count * 4;

    /* The filename now embeds the date/time it was opened at (see
     * fileopen_full_data()/get_current_test_log_path() in
     * filesystemModule.c), which this function has no way to reconstruct
     * on its own - several minutes elapse between test start and this T10
     * readback, so a freshly-computed "now" would not match. Reuse the
     * exact path captured at open time instead. testid is kept as a
     * parameter for documentation/API-symmetry with the write side, even
     * though it's no longer needed to build the filename here. */
    (void)testid;
    const char *filename = get_current_test_log_path();

    FILE *f = fopen(filename, "rb");
    if (f == NULL) return false;

    if (fseek(f, read_char_offset, SEEK_SET) != 0)
    {
        fclose(f);
        return false;
    }

    char *buf = (char *)malloc(read_char_count + 1);
    if (buf == NULL)
    {
        fclose(f);
        return false;
    }

    size_t got = fread(buf, 1, read_char_count, f);
    fclose(f);

    if (got != read_char_count)
    {
        free(buf);
        return false;
    }
    buf[read_char_count] = '\0';

    uint32_t sum = 0;
    uint32_t n_samples = (uint32_t)(read_char_count / 4);
    for (uint32_t i = 0; i < n_samples; i++)
    {
        uint32_t byte0 = 0, byte1 = 0;
        sscanf(&buf[i * 4],     "%2x", &byte0);
        sscanf(&buf[i * 4 + 2], "%2x", &byte1);
        uint16_t sample = (uint16_t)((byte1 << 8) | byte0);
        sum += sample;
    }
    free(buf);

    if (n_samples == 0) return false;

    /* Baseline-subtract here too (see t0_t10_process()'s comment) - this
     * path reads raw samples straight back out of the flash log, so it
     * never goes through the in-place s_raw subtraction above. */
    float avg = (float)sum / (float)n_samples;
    *out_value = (avg > (float)optical_value_ledoff) ? (avg - (float)optical_value_ledoff) : 0.0f;
    return true;
}

/* =========================================================
 *                      PUBLIC ENTRY POINT
 * ========================================================= */

bool t0_t10_process(uint16_t testid, uint16_t *out_t0_value, uint16_t *out_t10_value)
{
    if (out_t0_value == NULL || out_t10_value == NULL) return false;
    if (s_count < 2) return false;

    /* Python: self.data = [x - self.baseline for x in self.data] runs
     * BEFORE smoothing/pattern-finding (calculate_TValues). self.baseline
     * is the "LED off" optical reading taken during the optical
     * characterization sweep (CMD_GET_OPTICAL_VALUE / 0x13) at the start
     * of the test - optical_value_ledoff in this firmware, already used
     * for the exact same purpose in Final_result()'s absorption calc
     * ((t10-ledoff)/(t0-ledoff)). Subtract it here too, in place, so
     * every downstream stage (smoothing, drop detection, peak consensus,
     * knee-bend) sees baseline-subtracted values like the Python
     * reference does - not just the final reported t0_value. Clamp at 0
     * instead of wrapping if noise puts a sample below baseline. */
    for (uint32_t i = 0; i < s_count; i++)
    {
        s_raw[i] = (s_raw[i] > optical_value_ledoff) ? (uint16_t)(s_raw[i] - optical_value_ledoff) : 0;
    }

    smooth_series(s_raw, s_count, s_smooth);

    uint32_t diff_index = 0;
    if (!find_drop_point(s_smooth, s_count, &diff_index))
    {
        return false; /* no drop point found -> caller marks result INVALID */
    }
    uint32_t drop_point = diff_index + 1; /* Python: self._find_peaks(drop_point + 1, ...) */

    uint32_t t0_index = 0;
    float    t0_value = 0.0f;
    if (!run_peak_consensus(s_smooth, s_count, drop_point, &t0_index, &t0_value))
    {
        return false;
    }

    /* T10 = exactly 600s (60,000 samples @ 100Hz) after T0 */
    uint32_t t10_index = t0_index + T0_TO_T10_OFFSET_SAMPLES;
    if (t10_index >= s_total_seen)
    {
        return false; /* run didn't capture far enough to reach T0+600s */
    }

    float t10_value = 0.0f;
    if (!read_t10_from_log(testid, t10_index, &t10_value))
    {
        return false;
    }

    /* Python: wmean_t0_val = np.average(...).astype(int) -- truncates
     * (toward zero), does NOT round. t0_value is always >= 0 here, so a
     * plain cast reproduces that truncation exactly. t10_value has no
     * Python equivalent to match (see read_t10_from_log()'s header
     * comment on that deviation), so it keeps the round-to-nearest cast
     * appropriate for a raw sensor-code storage value. */
    *out_t0_value  = (uint16_t)t0_value;
    *out_t10_value = (uint16_t)(t10_value + 0.5f);

    printf("t0_t10_process: t0_index=%u t0_value=%u t10_index=%u t10_value=%u\n",
           (unsigned)t0_index, (unsigned)*out_t0_value, (unsigned)t10_index, (unsigned)*out_t10_value);

    return true;
}
