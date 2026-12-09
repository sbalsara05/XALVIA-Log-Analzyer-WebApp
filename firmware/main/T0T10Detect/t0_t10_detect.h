/*
 * t0_t10_detect.h
 *
 * New T0 / T10 detection for the THC optical result.
 *
 * Replaces the old "first packet / last packet average" method of picking
 * T0 and T10 (see filesystemModule.c: log_data_full(), first_data/last_data)
 * with:
 *
 *   T0  - found by looking for a drop in the optical signal within the
 *         first 10,000 samples (100 s @ 100 Hz) of a run, then locating
 *         where the signal has come back up and stabilized (peak-consensus
 *         voting with a knee-bend fallback). Algorithm per method_review.md
 *         (user-supplied spec, uploaded to this conversation).
 *
 *   T10 - the (smoothed) optical sample exactly 600 seconds (60,000
 *         samples @ 100 Hz) after T0, read back directly from the
 *         already-logged hi-rez hex file on the flash filesystem (no need
 *         to hold the full test in RAM).
 *
 * Design basis (agreed with the user, see conversation):
 *   - Only the first 10,000 samples are ever held in RAM. PSRAM is not
 *     required.
 *   - T8 / T9 multi-point classification from method_review.md was
 *     DROPPED. Only T0 and T10 are computed, and the result is the
 *     existing single-threshold cal_value/cutoff_value comparison already
 *     used in Final_result() (Xaliva_UI_main.c).
 *   - Packet framing during hi-rez streaming is regular/deterministic, so
 *     the T10 byte offset in the log file is computed arithmetically
 *     instead of via a sidecar index.
 *   - If T0 cannot be found, or T10 falls outside the data actually
 *     captured, the caller should treat this as INVALID (Result_detected
 *     = 3), matching the existing error-path convention in
 *     Xaliva_UI_main.c.
 *
 * The T0 detection algorithm (drop point / find_peak / peak-consensus
 * voting / knee bend fallback) was rewritten to match the user-supplied
 * Python reference implementation (a Jupyter/analysis-notebook class)
 * rather than the earlier, less precise method_review.md prose summary -
 * the Python is the source of truth for exact thresholds, loop bounds,
 * and tie-break behavior. One deliberate, flagged deviation remains: the
 * Python's knee-bend fallback searches for the global max and uses the
 * very last sample of the WHOLE test as a chord endpoint; this firmware
 * only ever holds the first 10,000 samples (100 s) in RAM (per the
 * no-PSRAM decision above), so the knee-bend fallback here is restricted
 * to that same 100 s window. Knee-bend is a rare fallback (only reached
 * when a voted peak lands exactly on the drop point), but if it matters
 * for your cartridge chemistry, flag it - it would need either more RAM
 * or a second flash re-read to fully match the Python.
 *
 * NOTE: This file has not been build-tested against the ESP-IDF toolchain
 * or run on hardware.
 */

#ifndef MAIN_T0T10DETECT_T0_T10_DETECT_H_
#define MAIN_T0T10DETECT_T0_T10_DETECT_H_

#include <stdint.h>
#include <stdbool.h>

/** Number of raw samples mirrored into RAM for T0 detection (100 s @ 100 Hz). */
#define T0_CAPTURE_WINDOW_SAMPLES   10000u

/** T0 drop search is restricted to samples below this index (per method_review.md). */
#define T0_DROP_SEARCH_LIMIT        6000u

/** T10 is exactly this many samples after T0 (600 s @ 100 Hz). */
#define T0_TO_T10_OFFSET_SAMPLES    60000u

/**
 * @brief Reset internal state and start mirroring incoming hi-rez samples.
 *        Call once, right when a new run-test's hi-rez log file is opened
 *        (Xaliva_UI_main.c, alongside fileopen_full_data()).
 */
void t0_capture_init(void);

/**
 * @brief Feed one just-received hi-rez UART packet (header + payload, the
 *        same buffer/size passed to log_data_full()) so its samples can be
 *        mirrored into the T0 detection window. Cheap no-op once the
 *        window is full. Call for every packet during hi-rez streaming,
 *        alongside the existing log_data_full() calls in stm_uart_comm.c.
 *
 * @param data Full packet buffer (14-byte header + payload), same as
 *             log_data_full()'s 'data' argument.
 * @param size Number of valid bytes in 'data'.
 */
void t0_capture_feed(const uint8_t *data, uint16_t size);

/**
 * @brief Run T0 detection over the captured window, then read T10 back
 *        from the hi-rez log file on flash. Call after the hi-rez capture
 *        has fully finished AND fileclose_full_data() has been called (the
 *        log file must be closed for writing before this reopens it for
 *        reading).
 *
 * @param testid        Same testid used for fileopen_full_data()/the log
 *                       file name.
 * @param out_t0_value  On success, the smoothed optical value at T0.
 * @param out_t10_value On success, the smoothed optical value at T10.
 * @return true on success (both out_* written), false if T0 could not be
 *         found or T10 falls outside the captured data - caller should
 *         treat this as an INVALID result.
 */
bool t0_t10_process(uint16_t testid, uint16_t *out_t0_value, uint16_t *out_t10_value);

#endif /* MAIN_T0T10DETECT_T0_T10_DETECT_H_ */
