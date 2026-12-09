package com.ricovr.xalivatimesync

import android.Manifest
import android.app.Activity
import android.bluetooth.*
import android.bluetooth.le.*
import android.content.ContentValues
import android.content.Context
import android.content.pm.PackageManager
import android.graphics.Color
import android.os.Build
import android.provider.MediaStore
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Gravity
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.Button
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.*
import java.util.zip.CRC32

class MainActivity : Activity() {

    companion object {
        private const val TAG = "XalivaTimeSync"
        private const val DEVICE_NAME = "RICOVR Xaliva"
        private const val SCAN_TIMEOUT_MS = 15000L
        private const val REQ_PERMISSIONS = 1001

        /* Time-sync service (0xFFA0) -- unchanged. */
        private val SERVICE_UUID = UUID.fromString("0000ffa0-0000-1000-8000-00805f9b34fb")
        private val CHAR_UUID    = UUID.fromString("0000ffa1-0000-1000-8000-00805f9b34fb")

        /* Firmware-OTA service (0xFFB0) -- see main/BLE/ble_ota.c for the wire protocol. */
        private val OTA_SERVICE_UUID = UUID.fromString("0000ffb0-0000-1000-8000-00805f9b34fb")
        private val OTA_CONTROL_UUID = UUID.fromString("0000ffb1-0000-1000-8000-00805f9b34fb")
        private val OTA_DATA_UUID    = UUID.fromString("0000ffb2-0000-1000-8000-00805f9b34fb")
        private val OTA_STATUS_UUID  = UUID.fromString("0000ffb3-0000-1000-8000-00805f9b34fb")
        private val CCCD_UUID        = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

        /* Test-log transfer service (0xFFC0) -- see main/BLE/ble_logxfer.h for the wire
         * protocol. It lives in the same BLE session as the OTA service, on the device's
         * Firmware Update > Update Via Bluetooth screen. */
        private val LOG_SERVICE_UUID = UUID.fromString("0000ffc0-0000-1000-8000-00805f9b34fb")
        private val LOG_CONTROL_UUID = UUID.fromString("0000ffc1-0000-1000-8000-00805f9b34fb")
        private val LOG_DATA_UUID    = UUID.fromString("0000ffc2-0000-1000-8000-00805f9b34fb")

        private const val LOG_OP_LIST:  Byte = 0x01
        private const val LOG_OP_GET:   Byte = 0x02
        private const val LOG_OP_ACK:   Byte = 0x03
        private const val LOG_OP_ABORT: Byte = 0x04
        private const val LOG_OP_SKIPPED: Byte = 0x05
        private const val LOG_OP_SAVED:   Byte = 0x06

        private const val LOG_REC_ENTRY      = 0x01
        private const val LOG_REC_LIST_END   = 0x02
        private const val LOG_REC_DATA       = 0x10
        private const val LOG_REC_FILE_END   = 0x11
        private const val LOG_REC_FILE_START = 0x12
        private const val LOG_REC_ERROR      = 0x7F

        private const val LOG_ACK_EVERY_BYTES = 2048
        private const val LOG_MAX_FILE_BYTES  = 8 * 1024 * 1024   /* sanity cap for one test log */
        private const val LOG_DIR_NAME        = "XalivaLogs"

        private const val OTA_OP_START: Byte = 0x01
        private const val OTA_OP_CHECK: Byte = 0x03  /* same 26-byte layout as START */

        private const val OTA_TARGET_STM32 = 1
        private const val OTA_TARGET_ESP32 = 2

        private const val OTA_PHASE_RECEIVING = 1
        private const val OTA_PHASE_VERIFYING = 2
        private const val OTA_PHASE_FLASHING  = 3
        private const val OTA_PHASE_SUCCESS   = 4
        private const val OTA_PHASE_ERROR     = 5
        /* Update-check handshake verdicts (see ble_ota.h) */
        private const val OTA_PHASE_CHECKING      = 6
        private const val OTA_PHASE_UP_TO_DATE    = 7
        private const val OTA_PHASE_UPDATE_NEEDED = 8

        /* How long an "up to date" verdict stays on screen (both here and on
         * the device) before the session moves on / disconnects. */
        private const val VERDICT_DISPLAY_MS = 2000L

        private const val CHUNK_SEND_DELAY_MS   = 20L   /* pacing between data writes  */
        private const val CHUNK_RETRY_DELAY_MS  = 50L   /* backoff when Android's write queue is full */

        /* Flow control: how many bytes we're allowed to have sent-but-not-yet-
         * confirmed-received by the device before pausing pumpNextChunk().
         * Without this, the sender blasts the whole file at a fixed 20ms/chunk
         * pace regardless of how fast the device can actually flash/write it;
         * the device's event queue overflows, chunks get silently dropped, and
         * the transfer stalls forever with no way to catch up (confirmed via
         * real-world testing: progress froze at 1% while Android kept firing
         * writes that the device was discarding).
         *
         * IMPORTANT: the device only confirms progress in 1% increments (it
         * notifies on percent change, not per-byte), so the window MUST be
         * bigger than one percent-tick's worth of bytes for the leg being
         * sent, or the sender pauses waiting for a confirmation the device
         * can mathematically never produce within that window -- a permanent
         * mutual deadlock. Confirmed via real-world testing: a fixed 4096-
         * byte window worked fine for the ~63KB STM32 image (~630B/percent)
         * but permanently wedged the ~793KB ESP32 image (~7930B/percent),
         * since 4096 < 7930 -- Android paused waiting for a percent update
         * the device could never send without more bytes than the window
         * allowed. otaWindowBytes (below) is now computed per-leg from the
         * actual file size instead of using this fixed constant. */
        private const val OTA_WINDOW_MARGIN_BYTES = 8192

        /* Google Drive as a distribution host has caveats (no SLA,
         * undocumented URL format, no built-in versioning) -- fine for now
         * per the agreed plan. Direct-download link format:
         *   https://drive.google.com/uc?export=download&id=FILE_ID */
        private const val STM32_FW_URL = "https://drive.google.com/uc?export=download&id=1h4dDAtTDwUAh7x22Qdkkfyo86m5YXy33"
        private const val ESP32_FW_URL = "https://drive.google.com/uc?export=download&id=1vV3xjNAKcTkazsEhpalwAvK82A7Aw9zB"

        /* Sanity floors for downloadFile() -- comfortably below the real
         * image sizes (STM32 ~62 KB, ESP32 ~750 KB) but well above what a
         * Drive error/login page would be, so a broken share link (private
         * file, revoked link, wrong ID) gets caught before it's ever sent
         * to the device instead of silently being flashed as "firmware". */
        private const val MIN_STM32_FW_BYTES = 30L * 1024
        private const val MIN_ESP32_FW_BYTES = 400L * 1024
    }

    private lateinit var btnConnect: Button
    private lateinit var tvStatus:   TextView

    private var bluetoothAdapter: BluetoothAdapter? = null
    private var bleScanner:       BluetoothLeScanner? = null
    private var gatt:             BluetoothGatt? = null
    private val handler = Handler(Looper.getMainLooper())
    private var scanning = false

    /* ── OTA session state ──────────────────────────────────────────────
     * The single Connect button doesn't know the mode up front: the device
     * advertises either the time-sync service (0xFFA0) or the OTA service
     * (0xFFB0) depending on which Xaliva screen is active -- never both.
     * otaMode is set in onServicesDiscovered() based on what's actually
     * there, and stays true for the whole update session (check -> send
     * only the legs that need it -> device restarts if the UI leg ran). */
    private var otaMode = false
    private var stm32WasUpdated = false  /* Core leg actually flashed this session */
    private var otaControlChar: BluetoothGattCharacteristic? = null
    private var otaDataChar:    BluetoothGattCharacteristic? = null
    private var otaStatusChar:  BluetoothGattCharacteristic? = null
    private var otaChunkSize = 20   /* replaced once the real MTU is known */

    private var stm32File: File? = null
    private var esp32File: File? = null
    private var stm32Sha1: ByteArray? = null
    private var esp32Sha1: ByteArray? = null

    private var otaTarget       = 0        /* which leg is currently being sent: 1=STM32, 2=ESP32 */
    private var otaSendStream:  FileInputStream? = null
    private var otaSendOffset   = 0
    private var otaPumpStarted  = false
    private var otaPendingChunk: ByteArray? = null
    private var otaPendingLen    = 0
    private var otaConfirmedBytes = 0      /* lower-bound estimate of bytes the device has actually
                                             * received for the current leg, derived from its percent
                                             * updates -- used to gate pumpNextChunk() so we never get
                                             * more than otaWindowBytes ahead of confirmed progress. */
    private var otaCurrentLegSize = 0      /* total size of the leg currently being sent, needed to
                                             * convert the device's 0-100 percent into a byte count. */
    private var otaWindowBytes = OTA_WINDOW_MARGIN_BYTES  /* computed per-leg in beginStm32Leg/
                                             * beginEsp32Leg -- always bigger than one percent-tick's
                                             * worth of bytes for THIS leg's size, so pumpNextChunk()
                                             * can never pause waiting for a confirmation the device
                                             * is mathematically unable to send within the window. */
    private var otaEsp32Confirmed = false  /* true once we've seen SUCCESS for target=ESP32 --
                                             * the disconnect that follows is the device rebooting
                                             * itself, not a failure. */
    private var otaTerminalMessageSet = false  /* true once otaFail() or the ESP32-SUCCESS
                                             * handler has already set the final status text --
                                             * tells the disconnect handler not to clobber it
                                             * with a generic message. */

    /* ── Test-log download session state ────────────────────────────────
     * logMode is set in onServicesDiscovered() when the device exposes the log
     * service (File Vault > Transfer screen); the single CONNECT button is used.
     * Flow: LIST -> for each file not already saved: GET -> buffer in RAM ->
     * verify size + CRC-32 -> save to Downloads/XalivaLogs -> next file. */
    private var logMode = false
    private var logTerminalMessageSet = false
    private var logControlChar: BluetoothGattCharacteristic? = null
    private var logDataChar:    BluetoothGattCharacteristic? = null
    private val logEntries = mutableListOf<Pair<String, Int>>()      /* name, size from LIST */
    private val logToGet   = java.util.ArrayDeque<Pair<String, Int>>() /* files still to download */
    private var logCurName: String? = null
    private var logCurSize = 0
    private var logBuf: ByteArray? = null
    private var logRecv = 0
    private var logLastAcked = 0
    private var logAwaitStart = false
    private var logTotalToGet = 0
    private var logDone = 0
    private var logSkipped = 0
    private var logFailed = 0
    private val logCtrlQueue = java.util.ArrayDeque<ByteArray>()
    private var logWriteBusy = false

    /* ── Lifecycle ───────────────────────────────────────────────────── */
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity     = Gravity.CENTER
            setBackgroundColor(Color.WHITE)
            setPadding(80, 80, 80, 80)
            layoutParams = LinearLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT)
        }

        ImageView(this).apply {
            setImageResource(R.drawable.ic_ricovr_logo)
            adjustViewBounds = true
            layoutParams = LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).also {
                it.gravity     = Gravity.CENTER_HORIZONTAL
                it.bottomMargin = 80
            }
            root.addView(this)
        }

        /* Single button: the device decides whether this session is a time
         * sync or a firmware update (see otaMode comment above). */
        btnConnect = Button(this).apply {
            text     = "CONNECT"
            textSize = 16f
            setTextColor(Color.WHITE)
            setBackgroundColor(Color.parseColor("#0057B8"))
            layoutParams = LinearLayout.LayoutParams(550, 140).also {
                it.gravity     = Gravity.CENTER_HORIZONTAL
                it.bottomMargin = 60
            }
            root.addView(this)
        }

        tvStatus = TextView(this).apply {
            text     = "Press CONNECT"
            textSize = 14f
            setTextColor(Color.parseColor("#555555"))
            gravity  = Gravity.CENTER
            layoutParams = LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT)
            root.addView(this)
        }

        setContentView(root)

        val bm = getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
        bluetoothAdapter = bm.adapter
        btnConnect.setOnClickListener { onConnectClicked() }
    }

    override fun onDestroy() {
        super.onDestroy()
        stopScan()
        otaSendStream?.close()
        gatt?.close()
        gatt = null
    }

    /* ── Buttons ─────────────────────────────────────────────────────── */
    private fun onConnectClicked() {
        if (bluetoothAdapter == null || !bluetoothAdapter!!.isEnabled) {
            setStatus("Bluetooth is off — please enable it and try again")
            return
        }
        otaMode = false               /* decided in onServicesDiscovered() */
        otaEsp32Confirmed = false
        otaTerminalMessageSet = false
        stm32WasUpdated = false
        logMode = false
        logTerminalMessageSet = false
        checkPermissionsAndScan()
    }

    private fun setButtonsEnabled(enabled: Boolean) {
        runOnUiThread { btnConnect.isEnabled = enabled }
    }

    /* ── Firmware download (Google Drive, background thread) ───────────
     * Small files (STM32/ESP32 images are both well under the OTA
     * partition cap of ~1.9MB) so Drive's virus-scan interstitial usually
     * doesn't trigger, but this handles it defensively: if the response
     * comes back as an HTML page instead of the binary, retry once with
     * a confirm token. */
    /* Runs after the OTA service has been discovered and the MTU negotiated
     * (we're connected the whole time -- the device shows "Checking for
     * updates..." while this downloads). On success it kicks off the
     * update-check handshake with the Core (STM32) target. */
    private fun downloadFirmwareFiles(g: BluetoothGatt) {
        try {
            val stm32 = downloadFile(STM32_FW_URL, "stm32_update.bin", MIN_STM32_FW_BYTES)
            val esp32 = downloadFile(ESP32_FW_URL, "esp32_update.bin", MIN_ESP32_FW_BYTES)
            stm32File = stm32
            esp32File = esp32
            stm32Sha1 = sha1Of(stm32)
            esp32Sha1 = sha1Of(esp32)
            Log.d(TAG, "Core image: ${stm32.length()} bytes, UI image: ${esp32.length()} bytes")
            handler.post {
                setStatus("Checking Core Firmware…")
                sendCheck(g, OTA_TARGET_STM32)
            }
        } catch (e: Exception) {
            Log.e(TAG, "Firmware download failed", e)
            handler.post {
                otaFail("Download failed: ${e.message}")
                g.disconnect()
            }
        }
    }

    private fun downloadFile(urlStr: String, name: String, minBytes: Long): File {
        var conn = openDriveConnection(urlStr)
        if (conn.contentType?.contains("text/html") == true) {
            conn.disconnect()
            conn = openDriveConnection("$urlStr&confirm=t")
        }
        if (conn.responseCode != HttpURLConnection.HTTP_OK)
            throw IOException("HTTP ${conn.responseCode} downloading $name")

        // Still HTML after the confirm-token retry means the link isn't
        // serving the binary at all (e.g. a Drive sign-in/permission page
        // because the file isn't shared as "Anyone with the link") --
        // bail out here instead of writing that page to disk as if it
        // were firmware.
        if (conn.contentType?.contains("text/html") == true) {
            conn.disconnect()
            throw IOException("$name: got a web page instead of the firmware file — " +
                "check the Google Drive share setting is \"Anyone with the link\"")
        }

        val outFile = File(filesDir, name)
        conn.inputStream.use { input ->
            FileOutputStream(outFile).use { output -> input.copyTo(output) }
        }
        conn.disconnect()

        if (outFile.length() < minBytes) {
            val size = outFile.length()
            outFile.delete()
            throw IOException("$name: downloaded file is only $size bytes " +
                "(expected at least $minBytes) — this isn't the real firmware image")
        }
        return outFile
    }

    private fun openDriveConnection(urlStr: String): HttpURLConnection {
        val conn = URL(urlStr).openConnection() as HttpURLConnection
        conn.instanceFollowRedirects = true
        conn.connectTimeout = 15000
        conn.readTimeout = 30000
        conn.connect()
        return conn
    }

    private fun sha1Of(f: File): ByteArray {
        val md = MessageDigest.getInstance("SHA-1")
        FileInputStream(f).use { fis ->
            val buf = ByteArray(8192)
            var n: Int
            while (fis.read(buf).also { n = it } > 0) md.update(buf, 0, n)
        }
        return md.digest()
    }

    /* ── Permissions ─────────────────────────────────────────────────── */
    private fun checkPermissionsAndScan() {
        val needed = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            if (!hasPermission(Manifest.permission.BLUETOOTH_SCAN))
                needed += Manifest.permission.BLUETOOTH_SCAN
            if (!hasPermission(Manifest.permission.BLUETOOTH_CONNECT))
                needed += Manifest.permission.BLUETOOTH_CONNECT
        } else {
            if (!hasPermission(Manifest.permission.ACCESS_FINE_LOCATION))
                needed += Manifest.permission.ACCESS_FINE_LOCATION
        }
        if (needed.isEmpty()) startScan()
        else requestPermissions(needed.toTypedArray(), REQ_PERMISSIONS)
    }

    override fun onRequestPermissionsResult(
        requestCode: Int, permissions: Array<out String>, grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_PERMISSIONS) {
            if (grantResults.all { it == PackageManager.PERMISSION_GRANTED }) startScan()
            else {
                setStatus("Permissions denied — cannot scan for BLE devices")
                setButtonsEnabled(true)
            }
        }
    }

    private fun hasPermission(p: String) =
        checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED

    /* ── Scan ────────────────────────────────────────────────────────── */
    private fun startScan() {
        if (scanning) return
        bleScanner = bluetoothAdapter!!.bluetoothLeScanner
        if (bleScanner == null) { setStatus("BLE scanner unavailable"); setButtonsEnabled(true); return }

        val filter   = ScanFilter.Builder().setDeviceName(DEVICE_NAME).build()
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()

        scanning = true
        setButtonsEnabled(false)
        setStatus("Scanning for $DEVICE_NAME…")
        bleScanner!!.startScan(listOf(filter), settings, scanCallback)

        handler.postDelayed({
            if (scanning) {
                stopScan()
                setStatus("Device not found — make sure BLE screen is active on Xaliva")
                setButtonsEnabled(true)
            }
        }, SCAN_TIMEOUT_MS)
    }

    private fun stopScan() {
        if (!scanning) return
        scanning = false
        bleScanner?.stopScan(scanCallback)
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            Log.d(TAG, "Found: ${result.device.name} ${result.device.address}")
            stopScan()
            setStatus("Found $DEVICE_NAME — connecting…")
            connect(result.device)
        }
        override fun onScanFailed(errorCode: Int) {
            setStatus("Scan failed (error $errorCode)")
            setButtonsEnabled(true)
            scanning = false
        }
    }

    /* ── Connect ─────────────────────────────────────────────────────── */
    private fun connect(device: BluetoothDevice) {
        gatt = device.connectGatt(this, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            when (newState) {
                BluetoothProfile.STATE_CONNECTED -> {
                    setStatus("Connected — discovering services…")
                    // Flush Android's stale GATT cache — cached handles from a prior
                    // firmware version cause writes to land on the wrong attribute,
                    // which NimBLE silently ACKs without calling our callback
                    try {
                        val refresh = g.javaClass.getMethod("refresh")
                        val ok = refresh.invoke(g) as Boolean
                        Log.d(TAG, "GATT cache refresh: $ok")
                    } catch (e: Exception) {
                        Log.w(TAG, "GATT cache refresh unavailable: ${e.message}")
                    }
                    handler.postDelayed({ g.discoverServices() }, 600)
                }
                BluetoothProfile.STATE_DISCONNECTED -> {
                    gatt?.close(); gatt = null
                    setButtonsEnabled(true)
                    if (logMode) {
                        if (!logTerminalMessageSet)
                            setStatus("Disconnected during log transfer (status=$status)")
                        logTerminalMessageSet = false
                        logMode = false
                        resetLogState()
                    } else if (otaTerminalMessageSet) {
                        // otaFail() or the ESP32-SUCCESS handler already set the
                        // final status text and (for otaFail) cleaned up -- don't
                        // clobber it with a generic disconnect message.
                        otaTerminalMessageSet = false
                        otaMode = false
                        resetOtaSendState()
                    } else if (otaMode) {
                        setStatus("Disconnected before update finished (status=$status)")
                        otaMode = false
                        resetOtaSendState()
                    } else {
                        if (status == BluetoothGatt.GATT_SUCCESS)
                            setStatus("Done — time sent successfully!")
                        else
                            setStatus("Disconnected (status=$status)")
                    }
                }
            }
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                setStatus("Service discovery failed (status=$status)")
                g.disconnect(); return
            }

            /* Test-log download: the device exposes the log service only on its
             * File Vault > Transfer screen (never together with the OTA or
             * time service), so finding it means "download the test logs". */
            val logSvc = g.getService(LOG_SERVICE_UUID)
            if (logSvc != null) {
                resetLogState()
                logMode = true
                logTerminalMessageSet = false
                logControlChar = logSvc.getCharacteristic(LOG_CONTROL_UUID)
                logDataChar    = logSvc.getCharacteristic(LOG_DATA_UUID)
                val logCccd = logDataChar?.getDescriptor(CCCD_UUID)
                if (logControlChar == null || logDataChar == null || logCccd == null) {
                    logFail("Test-log service incomplete — is the device firmware up to date?")
                    g.disconnect(); return
                }
                setStatus("Preparing log download…")
                g.setCharacteristicNotification(logDataChar, true)
                logCccd.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                g.writeDescriptor(logCccd)
                return
            }

            /* The device tells us which operation it wants by which service
             * it exposes: OTA service present -> firmware update requested;
             * time service present -> time sync requested. */
            val otaSvc = g.getService(OTA_SERVICE_UUID)
            if (otaSvc != null) {
                otaMode = true
                otaControlChar = otaSvc.getCharacteristic(OTA_CONTROL_UUID)
                otaDataChar    = otaSvc.getCharacteristic(OTA_DATA_UUID)
                otaStatusChar  = otaSvc.getCharacteristic(OTA_STATUS_UUID)
                if (otaControlChar == null || otaDataChar == null || otaStatusChar == null) {
                    otaFail("Update service incomplete — is device firmware up to date?")
                    g.disconnect(); return
                }
                val cccd = otaStatusChar!!.getDescriptor(CCCD_UUID)
                if (cccd == null) {
                    otaFail("Update service misconfigured (no notify descriptor)")
                    g.disconnect(); return
                }
                setStatus("Device requests firmware update — preparing…")
                g.setCharacteristicNotification(otaStatusChar, true)
                cccd.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                g.writeDescriptor(cccd)
                return
            }

            val char = g.getService(SERVICE_UUID)?.getCharacteristic(CHAR_UUID)
            if (char == null) {
                setStatus("No Xaliva service found — open a Bluetooth screen on the device")
                g.disconnect(); return
            }
            setStatus("Device requests time sync…")
            val payload = buildTimePayload()
            Log.d(TAG, "Writing: ${payload.joinToString(" ") { "%02X".format(it) }}")
            setStatus("Sending time…")
            char.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            char.value = payload
            val ok = g.writeCharacteristic(char)
            Log.d(TAG, "writeCharacteristic returned: $ok")
            if (!ok) {
                setStatus("Write failed — could not initiate write")
                g.disconnect()
            } else {
                // onCharacteristicWrite is not guaranteed for WRITE_NO_RESPONSE —
                // disconnect after a fixed delay instead
                setStatus("Time sent — disconnecting…")
                handler.postDelayed({ g.disconnect() }, 3000)
            }
        }

        override fun onDescriptorWrite(g: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
            if (logMode && descriptor.uuid == CCCD_UUID) {
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    logFail("Failed to enable log notifications (status=$status)")
                    g.disconnect(); return
                }
                setStatus("Negotiating link speed…")
                g.requestMtu(247)
                return
            }
            if (otaMode && descriptor.uuid == CCCD_UUID) {
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    otaFail("Failed to enable update notifications (status=$status)")
                    g.disconnect(); return
                }
                setStatus("Negotiating link speed…")
                g.requestMtu(247)
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            if (logMode) {
                Log.d(TAG, "MTU=$mtu (log download)")
                setStatus("Requesting test log list…")
                handler.removeCallbacks(logAckTimer)
                handler.postDelayed(logAckTimer, 1000)
                logSendControl(g, byteArrayOf(LOG_OP_LIST))
                return
            }
            if (!otaMode) return
            otaChunkSize = (mtu - 3 - 4).coerceIn(20, 252)
            Log.d(TAG, "MTU=$mtu -> chunk size=$otaChunkSize")
            /* Download + hash first (we didn't know the mode at button-press
             * time), then run the update-check handshake -- only legs that
             * actually differ get sent. */
            setStatus("Downloading firmware…")
            Thread { downloadFirmwareFiles(g) }.start()
        }

        override fun onCharacteristicWrite(
            g: BluetoothGatt, characteristic: BluetoothGattCharacteristic, status: Int
        ) {
            Log.d(TAG, "onCharacteristicWrite ${characteristic.uuid} status=$status")
            if (logMode && characteristic.uuid == LOG_CONTROL_UUID) {
                synchronized(logCtrlQueue) { logWriteBusy = false }
                logPumpControl(g)
            }
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic) {
            if (logMode && characteristic.uuid == LOG_DATA_UUID) {
                val rec = characteristic.value
                if (rec != null && rec.isNotEmpty()) handleLogRecord(g, rec)
                return
            }
            if (!otaMode || characteristic.uuid != OTA_STATUS_UUID) return
            val v = characteristic.value
            if (v == null || v.size < 8) return

            val phase   = v[0].toInt() and 0xFF
            val target  = v[1].toInt() and 0xFF
            val percent = v[2].toInt() and 0xFF
            val error   = v[3].toInt() and 0xFF
            val resendOffset = (v[4].toInt() and 0xFF) or
                                ((v[5].toInt() and 0xFF) shl 8) or
                                ((v[6].toInt() and 0xFF) shl 16) or
                                ((v[7].toInt() and 0xFF) shl 24)

            when (phase) {
                OTA_PHASE_RECEIVING -> {
                    setStatus("${targetName(target)}: $percent%")
                    if (!otaPumpStarted && target == otaTarget) {
                        otaPumpStarted = true
                        pumpNextChunk(g)
                    } else if (target == otaTarget) {
                        if (resendOffset != 0) {
                            // Device detected a gap and told us where to resume.
                            handleGapRewind(g, resendOffset)
                        } else if (otaCurrentLegSize > 0) {
                            // Normal progress update -- raise our confirmed-bytes
                            // floor so pumpNextChunk()'s window gate can advance.
                            val confirmed = (percent.toLong() * otaCurrentLegSize / 100).toInt()
                            if (confirmed > otaConfirmedBytes) otaConfirmedBytes = confirmed
                        }
                    }
                }
                OTA_PHASE_VERIFYING -> setStatus("${targetName(target)}: Verifying…")
                OTA_PHASE_FLASHING  -> setStatus("Flashing Core Firmware — please wait…")
                OTA_PHASE_CHECKING  -> setStatus("Checking ${targetName(target)}…")
                OTA_PHASE_UP_TO_DATE -> {
                    if (target == OTA_TARGET_STM32) {
                        setStatus("Core Firmware is up to date")
                        /* Let the device's "Core Firmware is Up To Date"
                         * screen be seen, then check the UI firmware. */
                        handler.postDelayed({
                            setStatus("Checking UI Firmware…")
                            sendCheck(g, OTA_TARGET_ESP32)
                        }, VERDICT_DISPLAY_MS)
                    } else if (target == OTA_TARGET_ESP32) {
                        /* Final verdict and nothing was sent for this leg --
                         * no reboot is coming, so WE end the session. */
                        otaTerminalMessageSet = true
                        setStatus(if (stm32WasUpdated)
                                      "Core Firmware updated — UI Firmware already up to date"
                                  else
                                      "Firmware is up to date — no update needed")
                        handler.postDelayed({ g.disconnect() }, VERDICT_DISPLAY_MS)
                    }
                }
                OTA_PHASE_UPDATE_NEEDED -> {
                    if (target == OTA_TARGET_STM32) beginStm32Leg(g)
                    else if (target == OTA_TARGET_ESP32) beginEsp32Leg(g)
                }
                OTA_PHASE_SUCCESS   -> {
                    if (target == OTA_TARGET_STM32) {
                        stm32WasUpdated = true
                        setStatus("Core Firmware updated — checking UI Firmware…")
                        /* Brief pause so the device's success screen is
                         * visible before the next check redraws it. */
                        handler.postDelayed({ sendCheck(g, OTA_TARGET_ESP32) }, 1500L)
                    } else if (target == OTA_TARGET_ESP32) {
                        otaEsp32Confirmed = true
                        otaTerminalMessageSet = true
                        setStatus("Firmware updated! Device is restarting…")
                        // Leave otaMode true -- onConnectionStateChange checks
                        // otaTerminalMessageSet to recognize the upcoming disconnect
                        // (from the device's esp_restart()) as expected success and
                        // avoid overwriting this message, then clears otaMode there.
                    }
                }
                OTA_PHASE_ERROR -> {
                    otaFail("Update failed: ${errorName(error)}")
                    g.disconnect()
                }
            }
        }
    }

    /* ── OTA data pump ───────────────────────────────────────────────── */
    private fun beginStm32Leg(g: BluetoothGatt) {
        val f = stm32File
        val sha1 = stm32Sha1
        if (f == null || sha1 == null) { otaFail("Core Firmware file missing"); g.disconnect(); return }
        resetOtaSendState()
        otaTarget = OTA_TARGET_STM32
        otaSendStream = FileInputStream(f)
        otaCurrentLegSize = f.length().toInt()
        otaWindowBytes = (otaCurrentLegSize / 100) + OTA_WINDOW_MARGIN_BYTES
        setStatus("Sending Core Firmware…")
        sendStart(g, OTA_TARGET_STM32, f.length().toInt(), sha1)
    }

    private fun beginEsp32Leg(g: BluetoothGatt) {
        val f = esp32File
        val sha1 = esp32Sha1
        if (f == null || sha1 == null) { otaFail("UI Firmware file missing"); g.disconnect(); return }
        resetOtaSendState()
        otaTarget = OTA_TARGET_ESP32
        otaSendStream = FileInputStream(f)
        otaCurrentLegSize = f.length().toInt()
        otaWindowBytes = (otaCurrentLegSize / 100) + OTA_WINDOW_MARGIN_BYTES
        setStatus("Sending UI Firmware…")
        sendStart(g, OTA_TARGET_ESP32, f.length().toInt(), sha1)
    }

    private fun resetOtaSendState() {
        otaSendStream?.close()
        otaSendStream = null
        otaSendOffset = 0
        otaPumpStarted = false
        otaPendingChunk = null
        otaPendingLen = 0
        otaConfirmedBytes = 0
        otaCurrentLegSize = 0
    }

    /* Device reported a gap (received offset != what it expected) and told us
     * the exact byte offset to resume from. Rewind our send position to that
     * point instead of leaving the transfer permanently stuck -- previously
     * a single dropped chunk (e.g. from the device's queue overflowing under
     * load) meant every subsequent chunk was rejected for the rest of the
     * leg, since nothing ever moved otaSendOffset backwards. */
    private fun handleGapRewind(g: BluetoothGatt, resendOffset: Int) {
        otaPendingChunk = null
        otaPendingLen = 0
        otaSendOffset = resendOffset
        if (otaConfirmedBytes > resendOffset) otaConfirmedBytes = resendOffset

        val stream = otaSendStream
        if (stream != null) {
            // Pump chain is still alive (mid-transfer, or paused on the
            // window gate) -- reposition it; its own reschedule will pick
            // this up on its next tick, no need to kick it manually.
            stream.channel.position(resendOffset.toLong())
        } else {
            // The chain already exited because we'd read to EOF and were
            // just waiting on the final notification -- reopen the file at
            // the resume point and manually restart pumping.
            val f = if (otaTarget == OTA_TARGET_STM32) stm32File else esp32File
            if (f == null) { otaFail("Firmware file missing during resend"); g.disconnect(); return }
            val newStream = FileInputStream(f)
            newStream.channel.position(resendOffset.toLong())
            otaSendStream = newStream
            pumpNextChunk(g)
        }
    }

    /* Update-check handshake: same 26-byte payload as START but opcode
     * CHECK -- asks the device to compare its current firmware against the
     * downloaded binary's (size, sha1) and answer UP_TO_DATE or
     * UPDATE_NEEDED via the status characteristic. */
    private fun sendCheck(g: BluetoothGatt, target: Int) {
        val f    = if (target == OTA_TARGET_STM32) stm32File else esp32File
        val sha1 = if (target == OTA_TARGET_STM32) stm32Sha1 else esp32Sha1
        if (f == null || sha1 == null) {
            otaFail("${targetName(target)} file missing")
            g.disconnect(); return
        }
        val size = f.length().toInt()
        val payload = ByteArray(26)
        payload[0] = OTA_OP_CHECK
        payload[1] = target.toByte()
        payload[2] = (size and 0xFF).toByte()
        payload[3] = ((size shr 8) and 0xFF).toByte()
        payload[4] = ((size shr 16) and 0xFF).toByte()
        payload[5] = ((size shr 24) and 0xFF).toByte()
        System.arraycopy(sha1, 0, payload, 6, 20)

        val ch = otaControlChar ?: return
        ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        ch.value = payload
        g.writeCharacteristic(ch)
    }

    private fun sendStart(g: BluetoothGatt, target: Int, size: Int, sha1: ByteArray) {
        val payload = ByteArray(26)
        payload[0] = OTA_OP_START
        payload[1] = target.toByte()
        payload[2] = (size and 0xFF).toByte()
        payload[3] = ((size shr 8) and 0xFF).toByte()
        payload[4] = ((size shr 16) and 0xFF).toByte()
        payload[5] = ((size shr 24) and 0xFF).toByte()
        System.arraycopy(sha1, 0, payload, 6, 20)

        val ch = otaControlChar ?: return
        ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        ch.value = payload
        g.writeCharacteristic(ch)
        // Data chunks start once the device confirms it's ready via the
        // first RECEIVING status notification for this target -- see
        // onCharacteristicChanged. Sending data immediately risks the
        // device still being mid-setup (opening the file / esp_ota_begin())
        // and silently dropping early chunks.
    }

    private fun pumpNextChunk(g: BluetoothGatt) {
        // Backpressure: don't get more than otaWindowBytes ahead of what the
        // device has actually confirmed receiving. Without this the sender
        // blasts the whole file on a fixed timer and has no idea the device
        // fell behind until it's already "finished" sending and just waits
        // forever for a notification that will never come. otaWindowBytes is
        // sized per-leg (see beginStm32Leg/beginEsp32Leg) so it's always
        // bigger than one percent-tick's worth of bytes -- otherwise this
        // gate can deadlock waiting for a confirmation the device can never
        // send within a too-small window (see OTA_WINDOW_MARGIN_BYTES).
        if (otaPendingChunk == null && otaSendOffset - otaConfirmedBytes >= otaWindowBytes) {
            handler.postDelayed({ pumpNextChunk(g) }, CHUNK_RETRY_DELAY_MS)
            return
        }

        if (otaPendingChunk == null) {
            val stream = otaSendStream
            if (stream == null) return
            val buf = ByteArray(otaChunkSize)
            val n = stream.read(buf)
            if (n <= 0) {
                stream.close()
                otaSendStream = null
                return   // all bytes sent -- wait for VERIFYING/SUCCESS/ERROR notification
            }
            otaPendingChunk = buf
            otaPendingLen = n
        }

        val n = otaPendingLen
        val payload = ByteArray(4 + n)
        payload[0] = (otaSendOffset and 0xFF).toByte()
        payload[1] = ((otaSendOffset shr 8) and 0xFF).toByte()
        payload[2] = ((otaSendOffset shr 16) and 0xFF).toByte()
        payload[3] = ((otaSendOffset shr 24) and 0xFF).toByte()
        System.arraycopy(otaPendingChunk!!, 0, payload, 4, n)

        val ch = otaDataChar ?: return
        ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        ch.value = payload
        val ok = g.writeCharacteristic(ch)
        if (ok) {
            otaSendOffset += n
            otaPendingChunk = null
            handler.postDelayed({ pumpNextChunk(g) }, CHUNK_SEND_DELAY_MS)
        } else {
            // Android's internal write queue is full -- retry the same
            // (still-pending) chunk shortly rather than dropping it.
            handler.postDelayed({ pumpNextChunk(g) }, CHUNK_RETRY_DELAY_MS)
        }
    }

    private fun targetName(t: Int) = when (t) {
        OTA_TARGET_STM32 -> "Core Firmware"
        OTA_TARGET_ESP32 -> "UI Firmware"
        else -> "Firmware"
    }

    private fun errorName(e: Int) = when (e) {
        1 -> "file corrupted in transit"
        2 -> "bad request"
        3 -> "device storage error"
        4 -> "Core Firmware not responding"
        5 -> "Core Firmware flash error"
        6 -> "UI Firmware flash error"
        else -> "unknown error"
    }

    private fun otaFail(msg: String) {
        setStatus(msg)
        resetOtaSendState()
        setButtonsEnabled(true)
        if (gatt == null) {
            // Not connected yet (e.g. the download itself failed) -- no
            // disconnect callback is coming, so clear otaMode right away.
            otaMode = false
        } else {
            // A disconnect is about to follow (callers of otaFail() that are
            // already connected always call g.disconnect() right after).
            // Leave otaMode/otaTerminalMessageSet set so onConnectionStateChange
            // recognizes it and doesn't overwrite this message.
            otaTerminalMessageSet = true
        }
    }

    /* ── Time payload ────────────────────────────────────────────────── */
    private fun buildTimePayload(): ByteArray {
        val cal     = Calendar.getInstance()
        val javaDay = cal.get(Calendar.DAY_OF_WEEK)
        val weekday = if (javaDay == Calendar.SUNDAY) 7 else (javaDay - 1)
        val month   = cal.get(Calendar.MONTH) + 1
        val day     = cal.get(Calendar.DAY_OF_MONTH)
        val year    = cal.get(Calendar.YEAR) - 2000
        val hours   = cal.get(Calendar.HOUR_OF_DAY)
        val minutes = cal.get(Calendar.MINUTE)
        val seconds = cal.get(Calendar.SECOND)
        Log.d(TAG, "Time: wd=$weekday mo=$month d=$day y=$year h=$hours m=$minutes s=$seconds")
        return byteArrayOf(
            weekday.toByte(), month.toByte(), day.toByte(), year.toByte(),
            hours.toByte(), minutes.toByte(), seconds.toByte(), 0x00
        )
    }

    /* ── UI ──────────────────────────────────────────────────────────── */
    private fun setStatus(msg: String) {
        Log.d(TAG, msg)
        runOnUiThread { tvStatus.text = msg }
    }

    /* ── Test-log download ───────────────────────────────────────────── */
    private var logWatchdog: Runnable? = null
    private var logLastPct = -1

    private fun u32(v: ByteArray, o: Int): Long =
        (v[o].toLong() and 0xFF) or
        ((v[o + 1].toLong() and 0xFF) shl 8) or
        ((v[o + 2].toLong() and 0xFF) shl 16) or
        ((v[o + 3].toLong() and 0xFF) shl 24)

    private fun le32(x: Int): ByteArray =
        byteArrayOf(x.toByte(), (x shr 8).toByte(), (x shr 16).toByte(), (x shr 24).toByte())

    private fun resetLogState() {
        handler.post {
            logWatchdog?.let { handler.removeCallbacks(it) }
            handler.removeCallbacks(logAckTimer)
        }
        logEntries.clear()
        logToGet.clear()
        logCurName = null
        logCurSize = 0
        logBuf = null
        logRecv = 0
        logLastAcked = 0
        logAwaitStart = false
        logTotalToGet = 0
        logDone = 0
        logSkipped = 0
        logFailed = 0
        synchronized(logCtrlQueue) { logCtrlQueue.clear(); logWriteBusy = false }
        logControlChar = null
        logDataChar = null
    }

    private fun logFail(msg: String) {
        logTerminalMessageSet = true
        setStatus(msg)
    }

    /* If the device goes quiet mid-session (e.g. someone backed out of the
     * screen without the link dropping), don't hang forever. */
    private fun logKickWatchdog(g: BluetoothGatt) {
        handler.post {
            logWatchdog?.let { handler.removeCallbacks(it) }
            val r = Runnable {
                if (logMode) {
                    logFail("Log transfer stalled — no data from the device")
                    g.disconnect()
                }
            }
            logWatchdog = r
            handler.postDelayed(r, 15000)
        }
    }

    private fun logFinish(g: BluetoothGatt, msg: String) {
        logTerminalMessageSet = true
        setStatus(msg)
        handler.post { logWatchdog?.let { handler.removeCallbacks(it) } }
        handler.postDelayed({ g.disconnect() }, 1500)
    }

    /* Control writes are serialized (Android allows one GATT operation at a
     * time) through a tiny queue; onCharacteristicWrite pumps the next one. */
    private fun logSendControl(g: BluetoothGatt, bytes: ByteArray) {
        synchronized(logCtrlQueue) { logCtrlQueue.addLast(bytes) }
        logPumpControl(g)
    }

    private fun logPumpControl(g: BluetoothGatt) {
        if (!logMode) return
        val ch = logControlChar ?: return
        var next: ByteArray? = null
        synchronized(logCtrlQueue) {
            if (!logWriteBusy) {
                next = logCtrlQueue.peekFirst()
                if (next != null) logWriteBusy = true
            }
        }
        val data = next ?: return
        ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        ch.value = data
        if (g.writeCharacteristic(ch)) {
            synchronized(logCtrlQueue) { logCtrlQueue.pollFirst() }
        } else {
            synchronized(logCtrlQueue) { logWriteBusy = false }
            handler.postDelayed({ logPumpControl(g) }, 30)   /* GATT busy: retry */
        }
        logKickWatchdog(g)
    }

    /* ACKs are cumulative and idempotent, so send them write-without-response
     * outside the serialized command queue: a lost or refused ACK is simply
     * superseded by the next one (and by the 1 s repeat timer below), instead
     * of stalling the device's send window. */
    private fun logSendAck(g: BluetoothGatt, offset: Int) {
        val ch = logControlChar ?: return
        val ok = synchronized(logCtrlQueue) {
            ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
            ch.value = byteArrayOf(LOG_OP_ACK) + le32(offset)
            g.writeCharacteristic(ch)
        }
        if (!ok) Log.d(TAG, "ACK $offset not sent (GATT busy)")
    }

    private val logAckTimer = object : Runnable {
        override fun run() {
            if (!logMode) return
            val g = gatt
            val buf = logBuf
            if (g != null && buf != null && logCurName != null && !logAwaitStart &&
                logRecv > 0 && logRecv < buf.size) {
                logSendAck(g, logRecv)
            }
            handler.postDelayed(this, 1000)
        }
    }

    private fun logGetCommand(name: String, offset: Int): ByteArray =
        byteArrayOf(LOG_OP_GET) + le32(offset) + name.toByteArray(Charsets.US_ASCII)

    private fun logStartNext(g: BluetoothGatt) {
        val next = logToGet.pollFirst()
        if (next == null) {
            logFinish(g, "Saved $logDone test log(s) to Downloads/$LOG_DIR_NAME" +
                    " (skipped $logSkipped already saved, $logFailed failed)")
            return
        }
        logCurName = next.first
        logCurSize = next.second
        logBuf = null
        logRecv = 0
        logLastAcked = 0
        logAwaitStart = true
        logLastPct = -1
        setStatus("Downloading ${next.first} (${logDone + logFailed + 1}/$logTotalToGet)…")
        logSendControl(g, logGetCommand(next.first, 0))
    }

    private fun logFileFailed(g: BluetoothGatt, why: String) {
        Log.w(TAG, "Log file ${logCurName} failed: $why")
        logFailed++
        logCurName = null
        logBuf = null
        logStartNext(g)
    }

    /* Ask the device to resume from what we already have. */
    private fun logResync(g: BluetoothGatt) {
        val name = logCurName ?: return
        logAwaitStart = true
        logSendControl(g, byteArrayOf(LOG_OP_ABORT))
        logSendControl(g, logGetCommand(name, logRecv))
    }

    private fun handleLogRecord(g: BluetoothGatt, v: ByteArray) {
        logKickWatchdog(g)
        when (v[0].toInt() and 0xFF) {
            LOG_REC_ENTRY -> {
                if (v.size < 6) return
                val size = u32(v, 1).toInt()
                val name = String(v, 5, v.size - 5, Charsets.US_ASCII)
                logEntries.add(name to size)
            }

            LOG_REC_LIST_END -> {
                logToGet.clear()
                logSkipped = 0
                for ((n, s) in logEntries) {
                    if (logAlreadySaved(n, s)) logSkipped++ else logToGet.addLast(n to s)
                }
                logTotalToGet = logToGet.size
                /* Tell the device how many listed files we already have, so its
                 * "X of N files" screen counts them as sent. */
                logSendControl(g, byteArrayOf(LOG_OP_SKIPPED, logSkipped.toByte(), (logSkipped shr 8).toByte()))
                when {
                    logEntries.isEmpty() -> logFinish(g, "No test logs on the device")
                    logToGet.isEmpty()   -> logFinish(g, "All ${logEntries.size} test logs are already saved")
                    else                 -> logStartNext(g)
                }
            }

            LOG_REC_FILE_START -> {
                if (v.size < 9 || logCurName == null) return
                val total = u32(v, 1).toInt()
                val start = u32(v, 5).toInt()
                if (total < 0 || total > LOG_MAX_FILE_BYTES) {
                    logFileFailed(g, "bad size $total"); return
                }
                val existing = logBuf
                if (existing == null || existing.size != total || start != logRecv) {
                    if (start != 0) { logFileFailed(g, "unexpected start offset $start"); return }
                    logBuf = ByteArray(total)
                    logRecv = 0
                    logLastAcked = 0
                }
                logAwaitStart = false
                if (total == 0) return    /* FILE_END follows immediately */
            }

            LOG_REC_DATA -> {
                if (v.size < 6 || logAwaitStart) return
                val buf = logBuf ?: return
                val off = u32(v, 1).toInt()
                val n = v.size - 5
                if (off != logRecv) { logResync(g); return }
                if (off + n > buf.size) { logFileFailed(g, "data past end of file"); return }
                System.arraycopy(v, 5, buf, off, n)
                logRecv += n
                if (logRecv - logLastAcked >= LOG_ACK_EVERY_BYTES || logRecv == buf.size) {
                    logLastAcked = logRecv
                    logSendAck(g, logRecv)
                }
                val pct = if (buf.isNotEmpty()) (logRecv.toLong() * 100 / buf.size).toInt() else 100
                if (pct != logLastPct) {
                    logLastPct = pct
                    setStatus("Downloading ${logCurName} (${logDone + logFailed + 1}/$logTotalToGet): $pct%")
                }
            }

            LOG_REC_FILE_END -> {
                if (v.size < 9 || logAwaitStart) return
                val name = logCurName ?: return
                val buf  = logBuf ?: return
                val total  = u32(v, 1).toInt()
                val crcDev = u32(v, 5)
                val crc = CRC32()
                crc.update(buf, 0, buf.size)
                if (logRecv != buf.size || total != buf.size || crc.value != crcDev) {
                    logFileFailed(g, "size/CRC mismatch (got $logRecv of $total bytes)")
                    return
                }
                try {
                    saveLogFile(name, buf)
                    logDone++
                    logSendControl(g, byteArrayOf(LOG_OP_SAVED))
                } catch (e: Exception) {
                    Log.w(TAG, "Saving $name failed: ${e.message}")
                    logFailed++
                }
                logCurName = null
                logBuf = null
                logStartNext(g)
            }

            LOG_REC_ERROR -> {
                val code = if (v.size > 1) v[1].toInt() and 0xFF else 0
                if (logCurName == null) {
                    logFail("Device refused the request (error $code)")
                    g.disconnect()
                } else {
                    logFileFailed(g, "device error $code")
                }
            }
        }
    }

    /* Saved under Downloads/XalivaLogs with the device's own file names, so the
     * Log Viewer opens them unchanged. API 29+ goes through MediaStore (no
     * storage permission needed); older Android falls back to the app's own
     * external files directory. */
    private fun logAlreadySaved(name: String, size: Int): Boolean {
        return try {
            if (Build.VERSION.SDK_INT >= 29) {
                val cursor = contentResolver.query(
                    MediaStore.Downloads.EXTERNAL_CONTENT_URI,
                    arrayOf(MediaStore.MediaColumns.SIZE),
                    "${MediaStore.MediaColumns.DISPLAY_NAME}=? AND ${MediaStore.MediaColumns.RELATIVE_PATH}=?",
                    arrayOf(name, "Download/$LOG_DIR_NAME/"),
                    null
                )
                cursor?.use { c ->
                    c.moveToFirst() && c.getLong(0) == size.toLong()
                } ?: false
            } else {
                val f = File(File(getExternalFilesDir(null), LOG_DIR_NAME), name)
                f.exists() && f.length() == size.toLong()
            }
        } catch (e: Exception) {
            Log.w(TAG, "Existing-file check failed for $name: ${e.message}")
            false
        }
    }

    private fun saveLogFile(name: String, data: ByteArray) {
        if (Build.VERSION.SDK_INT >= 29) {
            val resolver = contentResolver
            try {
                resolver.delete(
                    MediaStore.Downloads.EXTERNAL_CONTENT_URI,
                    "${MediaStore.MediaColumns.DISPLAY_NAME}=? AND ${MediaStore.MediaColumns.RELATIVE_PATH}=?",
                    arrayOf(name, "Download/$LOG_DIR_NAME/")
                )
            } catch (e: Exception) {
                Log.w(TAG, "Couldn't replace old $name: ${e.message}")
            }
            val values = ContentValues().apply {
                put(MediaStore.MediaColumns.DISPLAY_NAME, name)
                put(MediaStore.MediaColumns.MIME_TYPE, "text/plain")
                put(MediaStore.MediaColumns.RELATIVE_PATH, "Download/$LOG_DIR_NAME")
            }
            val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
                ?: throw IOException("MediaStore insert failed for $name")
            resolver.openOutputStream(uri)?.use { it.write(data) }
                ?: throw IOException("Couldn't open output for $name")
        } else {
            val dir = File(getExternalFilesDir(null), LOG_DIR_NAME)
            if (!dir.exists()) dir.mkdirs()
            File(dir, name).writeBytes(data)
        }
    }
}
