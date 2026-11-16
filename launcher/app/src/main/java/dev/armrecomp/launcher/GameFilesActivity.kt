package dev.armrecomp.launcher

import android.Manifest
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.View
import android.widget.*
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.work.WorkInfo
import dev.armrecomp.launcher.setup.*

class GameFilesActivity : AppCompatActivity() {

    private lateinit var setupManager: SetupManager
    private lateinit var checkpointStore: SetupCheckpointStore

    private var selectedRouteIndex = 0

    // Route 1: 1.4.3 RomFS + ExeFS dump (no keys needed)
    private var exefsFolderUri: Uri? = null
    private var singleRomfsUri: Uri? = null
    private var splitRomfsUris: List<Uri> = emptyList()
    private var isSplitRomfsMode = false

    // Route 2: Base 1.0.0 XCI/NSP + 1.4.3 Update NSP + prod.keys
    private var baseGame100Uri: Uri? = null
    private var update143NspUri: Uri? = null
    private var prodKeysUri: Uri? = null

    private lateinit var routeDumpContainer: LinearLayout
    private lateinit var routePackageContainer: LinearLayout
    private lateinit var errorBanner: TextView
    private lateinit var stepTitleText: TextView
    private lateinit var stepDetailText: TextView
    private lateinit var progressBar: ProgressBar
    private lateinit var btnStart: Button
    private lateinit var btnCancel: Button
    private lateinit var btnResume: Button

    private val pickExefsTree = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        uri?.let {
            exefsFolderUri = it
            findViewById<TextView>(R.id.tv_exefs_folder).text = "Folder: ${it.lastPathSegment}"
            clearError()
        }
    }
    private val pickSingleRomfs = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let {
            isSplitRomfsMode = false
            singleRomfsUri = it
            splitRomfsUris = emptyList()
            findViewById<TextView>(R.id.tv_romfs_dump).text = "Single image: ${it.lastPathSegment}"
            clearError()
        }
    }
    private val pickSplitRomfs = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) {
            isSplitRomfsMode = true
            splitRomfsUris = uris
            singleRomfsUri = null
            findViewById<TextView>(R.id.tv_romfs_dump).text = "Split parts selected: ${uris.size} files"
            clearError()
        }
    }

    private val pickBase100 = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let {
            baseGame100Uri = it
            findViewById<TextView>(R.id.tv_base_100).text = "Base 1.0.0: ${it.lastPathSegment}"
            clearError()
        }
    }
    private val pickUpdate143 = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let {
            update143NspUri = it
            findViewById<TextView>(R.id.tv_update_143).text = "Update 1.4.3: ${it.lastPathSegment}"
            clearError()
        }
    }
    private val pickProdKeys = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let {
            prodKeysUri = it
            findViewById<TextView>(R.id.tv_prod_keys).text = "Keys: ${it.lastPathSegment}"
            clearError()
        }
    }

    private val requestNotifPerm = registerForActivityResult(ActivityResultContracts.RequestPermission()) { _ ->
        attemptStartSetup()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setupManager = SetupManager(this)
        checkpointStore = SetupCheckpointStore(this)

        setContentView(buildSetupLayout())
        restoreCheckpointState()
        observeSetupProgress()
    }

    private fun buildSetupLayout(): View {
        val scroll = ScrollView(this)
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(48, 48, 48, 48)
        }
        scroll.addView(root)

        root.addView(TextView(this).apply {
            text = "On-Device Game Setup"
            textSize = 22f
            setPadding(0, 0, 0, 12)
        })

        root.addView(TextView(this).apply {
            text = "Every file is verified before anything is written; invalid selections are refused on the spot. Setup continues with the screen off and can be cancelled and resumed."
            textSize = 14f
            setPadding(0, 0, 0, 24)
        })

        val radioGroup = RadioGroup(this).apply { orientation = RadioGroup.VERTICAL }
        val rbDump = RadioButton(this).apply {
            id = View.generateViewId()
            text = "Route 1: 1.4.3 RomFS + ExeFS dump (no keys needed)"
            isChecked = true
        }
        val rbPackage = RadioButton(this).apply {
            id = View.generateViewId()
            text = "Route 2: XCI / NSP (1.0.0) + 1.4.3 Update NSP + prod.keys"
        }
        radioGroup.addView(rbDump)
        radioGroup.addView(rbPackage)
        root.addView(radioGroup)

        // Route 1 UI
        routeDumpContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, 20, 0, 20)
            addView(makeFileRow("ExeFS Folder (must contain main, sdk, subsdk0)", R.id.tv_exefs_folder, "Choose Folder") {
                pickExefsTree.launch(null)
            })
            addView(TextView(this@GameFilesActivity).apply {
                text = "1.4.3 RomFS (with update applied): pick single romfs.bin or split nxdumptool/hactool parts"
                textSize = 14f
                setPadding(0, 12, 0, 4)
            })
            addView(TextView(this@GameFilesActivity).apply {
                id = R.id.tv_romfs_dump
                text = "Not selected"
                setPadding(0, 0, 0, 8)
            })
            val romfsBtnRow = LinearLayout(this@GameFilesActivity).apply { orientation = LinearLayout.HORIZONTAL }
            romfsBtnRow.addView(Button(this@GameFilesActivity).apply {
                text = "Pick romfs.bin"
                setOnClickListener { pickSingleRomfs.launch(arrayOf("*/*")) }
            })
            romfsBtnRow.addView(Button(this@GameFilesActivity).apply {
                text = "Pick Split Parts"
                setOnClickListener { pickSplitRomfs.launch(arrayOf("*/*")) }
            })
            addView(romfsBtnRow)
        }
        root.addView(routeDumpContainer)

        // Route 2 UI
        routePackageContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            setPadding(0, 20, 0, 20)
            addView(makeFileRow("Base Game 1.0.0 (.xci or .nsp)", R.id.tv_base_100, "Choose File") {
                pickBase100.launch(arrayOf("*/*"))
            })
            addView(makeFileRow("1.4.3 Update (.nsp)", R.id.tv_update_143, "Choose File") {
                pickUpdate143.launch(arrayOf("*/*"))
            })
            addView(makeFileRow("Console prod.keys (Lockpick_RCM)", R.id.tv_prod_keys, "Choose File") {
                pickProdKeys.launch(arrayOf("*/*"))
            })
        }
        root.addView(routePackageContainer)

        radioGroup.setOnCheckedChangeListener { _, checkedId ->
            clearError()
            if (checkedId == rbDump.id) {
                selectedRouteIndex = 0
                routeDumpContainer.visibility = View.VISIBLE
                routePackageContainer.visibility = View.GONE
            } else {
                selectedRouteIndex = 1
                routeDumpContainer.visibility = View.GONE
                routePackageContainer.visibility = View.VISIBLE
            }
        }

        errorBanner = TextView(this).apply {
            visibility = View.GONE
            setBackgroundColor(0xFFB00020.toInt())
            setTextColor(0xFFFFFFFF.toInt())
            setPadding(32, 24, 32, 24)
            textSize = 14f
        }
        root.addView(errorBanner)

        stepTitleText = TextView(this).apply {
            text = "Status: Ready"
            textSize = 16f
            setPadding(0, 24, 0, 8)
        }
        stepDetailText = TextView(this).apply {
            text = "Select your files above and tap Verify & Start Setup."
            textSize = 13f
            setPadding(0, 0, 0, 12)
        }
        progressBar = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            progress = 0
        }
        root.addView(stepTitleText)
        root.addView(stepDetailText)
        root.addView(progressBar)

        val btnRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, 24, 0, 0)
        }
        btnStart = Button(this).apply {
            text = "Verify & Start Setup"
            setOnClickListener { onStartClicked() }
        }
        btnCancel = Button(this).apply {
            text = "Cancel"
            isEnabled = false
            setOnClickListener {
                setupManager.cancelSetup()
                btnCancel.isEnabled = false
                btnResume.isEnabled = true
                stepTitleText.text = "Status: Cancelled"
                stepDetailText.text = "Progress saved. Tap Resume to continue from last checkpoint."
            }
        }
        btnResume = Button(this).apply {
            text = "Resume"
            isEnabled = false
            setOnClickListener {
                if (setupManager.resumeSetup()) {
                    btnResume.isEnabled = false
                    btnCancel.isEnabled = true
                }
            }
        }
        btnRow.addView(btnStart)
        btnRow.addView(btnCancel)
        btnRow.addView(btnResume)
        root.addView(btnRow)

        return scroll
    }

    private fun makeFileRow(label: String, statusViewId: Int, buttonText: String, onPick: () -> Unit): View {
        return LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, 12, 0, 12)
            addView(TextView(this@GameFilesActivity).apply {
                text = label
                textSize = 14f
            })
            val row = LinearLayout(this@GameFilesActivity).apply { orientation = LinearLayout.HORIZONTAL }
            val tvStatus = TextView(this@GameFilesActivity).apply {
                id = statusViewId
                text = "Not selected"
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            val btnPick = Button(this@GameFilesActivity).apply {
                text = buttonText
                setOnClickListener { onPick() }
            }
            row.addView(tvStatus)
            row.addView(btnPick)
            addView(row)
        }
    }

    private fun onStartClicked() {
        clearError()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS)
            != PackageManager.PERMISSION_GRANTED
        ) {
            requestNotifPerm.launch(Manifest.permission.POST_NOTIFICATIONS)
            return
        }
        attemptStartSetup()
    }

    private fun attemptStartSetup() {
        val route = if (selectedRouteIndex == 0) {
            val exefsDir = exefsFolderUri
                ?: return showError("ExeFS Folder", "Select the ExeFS folder containing main, sdk, and subsdk0.")
            val romfsSrc = when {
                isSplitRomfsMode && splitRomfsUris.isNotEmpty() -> RomFsSource.SplitParts(splitRomfsUris)
                singleRomfsUri != null -> RomFsSource.SingleImage(singleRomfsUri!!)
                else -> return showError("1.4.3 RomFS", "Select either romfs.bin or all split RomFS part files.")
            }
            SetupRoute.RomFsExeFsDump(exefsDir, romfsSrc)
        } else {
            val base = baseGame100Uri
                ?: return showError("Base 1.0.0", "Select the base 1.0.0 XCI or NSP file.")
            val upd = update143NspUri
                ?: return showError("1.4.3 Update", "Select the 1.4.3 update NSP file.")
            val keys = prodKeysUri
                ?: return showError("prod.keys", "Select your console's prod.keys file (Lockpick_RCM).")
            SetupRoute.XciNspWithUpdateAndKeys(base, upd, keys)
        }

        when (val result = setupManager.validateAndStart(route)) {
            is ValidationResult.Rejected -> showError(result.field, result.reason)
            is ValidationResult.Valid -> {
                stepTitleText.text = "Step 1/${SetupStep.entries.size}: Verified"
                stepDetailText.text = result.summary
                btnStart.isEnabled = false
                btnCancel.isEnabled = true
                btnResume.isEnabled = false
            }
        }
    }

    private fun observeSetupProgress() {
        setupManager.observeWorkInfo().observe(this) { infos ->
            val info = infos.firstOrNull() ?: return@observe
            val cp = checkpointStore.load()

            when (info.state) {
                WorkInfo.State.RUNNING, WorkInfo.State.ENQUEUED -> {
                    val stepName = info.progress.getString("step") ?: cp?.currentStep?.name
                    val step = stepName?.let { runCatching { SetupStep.valueOf(it) }.getOrNull() } ?: SetupStep.VALIDATE
                    val pct = info.progress.getInt("pct", cp?.stepProgressPercent ?: 0)
                    val detail = info.progress.getString("detail") ?: cp?.statusDetail ?: "Working..."

                    stepTitleText.text = "Step ${step.index + 1}/${SetupStep.entries.size}: ${step.title}"
                    stepDetailText.text = detail
                    progressBar.isIndeterminate = (pct == 0)
                    progressBar.progress = pct
                    btnStart.isEnabled = false
                    btnCancel.isEnabled = true
                    btnResume.isEnabled = false
                }
                WorkInfo.State.SUCCEEDED -> {
                    stepTitleText.text = "Setup Complete"
                    stepDetailText.text = "All files verified, lifted, and compiled. Ready to launch."
                    progressBar.isIndeterminate = false
                    progressBar.progress = 100
                    btnStart.isEnabled = true
                    btnCancel.isEnabled = false
                    btnResume.isEnabled = false
                }
                WorkInfo.State.CANCELLED -> {
                    stepTitleText.text = "Setup Cancelled"
                    stepDetailText.text = "Paused at checkpoint. Tap Resume to continue."
                    btnStart.isEnabled = true
                    btnCancel.isEnabled = false
                    btnResume.isEnabled = setupManager.canResume()
                }
                WorkInfo.State.FAILED -> {
                    val wasCancelled = info.outputData.getBoolean("cancelled", false)
                    if (wasCancelled) {
                        stepTitleText.text = "Setup Cancelled"
                        stepDetailText.text = "Paused at checkpoint. Tap Resume to continue."
                        btnResume.isEnabled = setupManager.canResume()
                    } else {
                        val err = info.outputData.getString("error") ?: "Setup failed."
                        showError("Setup Error", err)
                        btnResume.isEnabled = setupManager.canResume()
                    }
                    btnStart.isEnabled = true
                    btnCancel.isEnabled = false
                }
                else -> Unit
            }
        }
    }

    private fun restoreCheckpointState() {
        val cp = checkpointStore.load() ?: return
        stepTitleText.text = "Saved Checkpoint — Step ${cp.currentStep.index + 1}/${SetupStep.entries.size}: ${cp.currentStep.title}"
        stepDetailText.text = cp.statusDetail
        progressBar.progress = cp.stepProgressPercent
        btnResume.isEnabled = cp.isPausedOrCancelled
    }

    private fun showError(field: String, reason: String) {
        errorBanner.text = "Rejected ($field): $reason"
        errorBanner.visibility = View.VISIBLE
    }

    private fun clearError() {
        errorBanner.visibility = View.GONE
    }
}
