package com.bmw.sshactivator

import android.graphics.Color
import android.net.Network
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.view.View
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.appcompat.app.AppCompatActivity
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.bmw.sshactivator.databinding.ActivityMainBinding
import com.bmw.xdrivemanager.HeadUnitInstaller
import com.bmw.xdrivemanager.HeadUnitPackages
import com.bmw.xdrivemanager.PackageSpec
import com.bmw.xdrivemanager.discovery.DiscoveryState
import com.bmw.xdrivemanager.discovery.DiscoveryViewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.net.InetAddress
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class MainActivity : AppCompatActivity() {

    private lateinit var binding: ActivityMainBinding
    private val discoveryViewModel: DiscoveryViewModel by viewModels()
    private val timeFormat = SimpleDateFormat("HH:mm:ss", Locale.getDefault())
    private var lastDiscoveredIp: String? = null
    private var lastDiscoveredNetwork: Network? = null
    private var lastDiscoveredLocalAddress: InetAddress? = null

    private val pickCarPlayTarLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri != null) {
            val fileName = resolveDisplayName(uri) ?: "carplay-entrynav-custom.tar"
            startCarPlayInstallation(uri, fileName)
        }
    }

    private val pickAATarLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri != null) {
            val fileName = resolveDisplayName(uri) ?: "aa-entrynav-custom.tar"
            startAAInstallation(uri, fileName)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        setupListeners()
        observeDiscovery()
    }

    private fun observeDiscovery() {
        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                discoveryViewModel.discoveryState.collect { state ->
                    handleDiscoveryState(state)
                }
            }
        }
    }

    private fun handleDiscoveryState(state: DiscoveryState) {
        when (state) {
            is DiscoveryState.Idle -> {
                binding.tvDiscoveryIcon.text = "⚪"
                binding.tvDiscoveryStatus.text = "Ожидание запуска поиска..."
                binding.cardDiscovery.strokeColor = Color.parseColor("#30363D")
                binding.layoutDiscoveryBadges.visibility = View.GONE
            }
            is DiscoveryState.Searching -> {
                binding.tvDiscoveryIcon.text = if (state.adapterWithoutAddress) "⚠️" else "🟡"
                binding.tvDiscoveryStatus.text = state.message
                binding.cardDiscovery.strokeColor = if (state.adapterWithoutAddress) Color.parseColor("#F59E0B") else Color.parseColor("#30363D")
                binding.layoutDiscoveryBadges.visibility = View.GONE
            }
            is DiscoveryState.Error -> {
                binding.tvDiscoveryIcon.text = "🔴"
                binding.tvDiscoveryStatus.text = "Ошибка: ${state.message}"
                binding.cardDiscovery.strokeColor = Color.parseColor("#EF4444")
                binding.layoutDiscoveryBadges.visibility = View.GONE
            }
            is DiscoveryState.Discovered -> {
                val hu = state.headUnit
                lastDiscoveredNetwork = hu.network
                lastDiscoveredLocalAddress = hu.localAddress
                binding.tvDiscoveryIcon.text = "🟢"
                val readyText = when {
                    hu.isSshReady -> "SSH открыт (порт 22)"
                    hu.isDiagReady -> "Шлюз ENET доступен (порт 6801 открыт, требуется активация SSH)"
                    else -> "Сетевое устройство обнаружено"
                }
                binding.tvDiscoveryStatus.text = "ГУ найдено: ${hu.ip} • $readyText"
                binding.cardDiscovery.strokeColor = Color.parseColor("#10B981")

                // Auto-fill IP only if it has ENET port 6801 open or user hasn't focused/entered another IP
                val currentText = binding.etIpAddress.text.toString().trim()
                if (!binding.etIpAddress.hasFocus() && (hu.port6801Open || currentText.isEmpty() || currentText == "169.254.1.0")) {
                    binding.etIpAddress.setText(hu.ip)
                }

                // Update Port & Interface Badges
                binding.layoutDiscoveryBadges.visibility = View.VISIBLE
                binding.badgeInterface.text = hu.interfaceName ?: "eth0"

                if (hu.port22Open) {
                    binding.badgeSsh.text = "SSH: 22 [ОТКРЫТ]"
                    binding.badgeSsh.setTextColor(Color.parseColor("#34D399"))
                } else {
                    binding.badgeSsh.text = "SSH: 22 [ЗАКРЫТ]"
                    binding.badgeSsh.setTextColor(Color.parseColor("#EF4444"))
                }

                if (hu.port6801Open) {
                    binding.badgeDiag.text = "ENET: 6801 [ОТКРЫТ]"
                    binding.badgeDiag.setTextColor(Color.parseColor("#34D399"))
                } else {
                    binding.badgeDiag.text = "ENET: 6801 [ЗАКРЫТ]"
                    binding.badgeDiag.setTextColor(Color.parseColor("#EF4444"))
                }

                if (lastDiscoveredIp != hu.ip) {
                    lastDiscoveredIp = hu.ip
                    appendLog("Обнаружено ГУ на ${hu.ip} (${hu.interfaceName ?: "LAN"}, SSH: ${if (hu.port22Open) "ОТКРЫТ" else "ЗАКРЫТ"}, ENET: ${if (hu.port6801Open) "ОТКРЫТ" else "ЗАКРЫТ"})")
                }
            }
        }
    }

    private fun setupListeners() {
        binding.btnRescan.setOnClickListener {
            val currentIp = binding.etIpAddress.text.toString().trim()
            lastDiscoveredIp = null
            discoveryViewModel.startScan(currentIp.ifEmpty { null })
            appendLog("Запущен повторный поиск ГУ...")
        }

        // IP presets
        binding.btnEnetPreset.setOnClickListener {
            binding.etIpAddress.setText("169.254.1.0")
        }

        binding.btnBenchPreset.setOnClickListener {
            binding.etIpAddress.setText("192.168.16.101")
        }

        binding.btnClearLog.setOnClickListener {
            binding.tvConsole.text = ""
        }

        // =========================================================================
        // BUTTON 1: DEDICATED SSH ACTIVATION (UDS over ENET Port 6801)
        // =========================================================================
        binding.btnActivateSsh.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener

            setUiEnabled(false)
            binding.progressBar.visibility = View.VISIBLE
            binding.tvProgressStatus.visibility = View.VISIBLE
            binding.progressBar.progress = 0
            appendLog("\n=======================================================")
            appendLog("🔓 КНОПКА 1: АКТИВАЦИЯ SSH НА $ip:6801")
            appendLog("=======================================================")

            lifecycleScope.launch(Dispatchers.IO) {
                val installer = HeadUnitInstaller(
                    context = applicationContext,
                    host = ip,
                    password = getPassword(),
                    network = lastDiscoveredNetwork,
                    localAddress = lastDiscoveredLocalAddress,
                    onProgress = { msg, pct ->
                        lifecycleScope.launch(Dispatchers.Main) {
                            appendLog("[${pct.toInt()}%] $msg")
                            binding.progressBar.progress = pct.toInt()
                            binding.tvProgressStatus.text = msg
                        }
                    }
                )

                val result = installer.activateSsh()

                withContext(Dispatchers.Main) {
                    setUiEnabled(true)
                    binding.progressBar.visibility = View.GONE
                    binding.tvProgressStatus.visibility = View.GONE

                    if (result.success) {
                        appendLog("\n>>> УСПЕХ: ${result.message} <<<")
                        Toast.makeText(this@MainActivity, "SSH активирован! Теперь нажмите 'Установить плагин sxDrive'.", Toast.LENGTH_LONG).show()
                    } else {
                        appendLog("\n>>> СБОЙ: ${result.message} <<<")
                        Toast.makeText(this@MainActivity, "Ошибка: ${result.message}", Toast.LENGTH_LONG).show()
                    }
                }
            }
        }

        // Check Port 22
        binding.btnCheckSsh.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Проверка порта 22 (SSH)") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                val open = installer.checkPort(22, 3000)
                if (open) {
                    "Порт 22 ОТКРЫТ на $ip!\nСлужба OpenSSH готова к приему сессий."
                } else {
                    "Порт 22 ЗАКРЫТ на $ip.\nНажмите кнопку '1. Активировать SSH' для разблокировки."
                }
            }
        }

        // =========================================================================
        // ID6APPS / BOOSTDECK UNIFIED MANAGER
        // =========================================================================
        binding.btnCheckCompatibility.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            val pass = getPassword()
            val selected = getSelectedPackages()

            setUiEnabled(false)
            binding.progressBar.visibility = View.VISIBLE
            binding.tvProgressStatus.visibility = View.VISIBLE
            binding.progressBar.progress = 0
            appendLog("\n=======================================================")
            appendLog("🔍 ПРОВЕРКА СОВМЕСТИМОСТИ (ID6Apps / BoostDeck) НА $ip")
            appendLog("=======================================================")

            lifecycleScope.launch(Dispatchers.IO) {
                val installer = HeadUnitInstaller(
                    context = applicationContext,
                    host = ip,
                    password = pass,
                    network = lastDiscoveredNetwork,
                    localAddress = lastDiscoveredLocalAddress,
                    onProgress = { msg, pct ->
                        lifecycleScope.launch(Dispatchers.Main) {
                            appendLog("[${pct.toInt()}%] $msg")
                            binding.progressBar.progress = pct.toInt()
                            binding.tvProgressStatus.text = msg
                        }
                    }
                )
                val result = installer.checkCompatibility(selected)
                withContext(Dispatchers.Main) {
                    setUiEnabled(true)
                    binding.progressBar.visibility = View.GONE
                    binding.tvProgressStatus.visibility = View.GONE
                    appendLog(if (result.success) "\n>>> ГОТОВО: ${result.message} <<<" else "\n>>> СБОЙ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, result.message, Toast.LENGTH_LONG).show()
                }
            }
        }

        binding.btnInstallSelected.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            val pass = getPassword()
            val selected = getSelectedPackages()
            if (selected.isEmpty()) {
                Toast.makeText(this, "Выберите хотя бы один плагин!", Toast.LENGTH_SHORT).show()
                return@setOnClickListener
            }

            setUiEnabled(false)
            binding.progressBar.visibility = View.VISIBLE
            binding.tvProgressStatus.visibility = View.VISIBLE
            binding.progressBar.progress = 0
            appendLog("\n=======================================================")
            appendLog("📦 УСТАНОВКА ВЫБРАННЫХ ПЛАГИНОВ (${selected.size}) НА $ip")
            appendLog("=======================================================")

            lifecycleScope.launch(Dispatchers.IO) {
                val installer = HeadUnitInstaller(
                    context = applicationContext,
                    host = ip,
                    password = pass,
                    network = lastDiscoveredNetwork,
                    localAddress = lastDiscoveredLocalAddress,
                    onProgress = { msg, pct ->
                        lifecycleScope.launch(Dispatchers.Main) {
                            appendLog("[${pct.toInt()}%] $msg")
                            binding.progressBar.progress = pct.toInt()
                            binding.tvProgressStatus.text = msg
                        }
                    }
                )
                val result = installer.installPackages(selected)
                withContext(Dispatchers.Main) {
                    setUiEnabled(true)
                    binding.progressBar.visibility = View.GONE
                    binding.tvProgressStatus.visibility = View.GONE
                    appendLog(if (result.success) "\n>>> УСПЕХ: ${result.message} <<<" else "\n>>> СБОЙ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, result.message, Toast.LENGTH_LONG).show()
                }
            }
        }

        binding.btnRebootHu.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            val pass = getPassword()

            setUiEnabled(false)
            binding.progressBar.visibility = View.VISIBLE
            binding.tvProgressStatus.visibility = View.VISIBLE
            binding.progressBar.progress = 0
            appendLog("\n=======================================================")
            appendLog("🔄 ПЕРЕЗАГРУЗКА ГУ (Flare Drive: systemctl reboot --force)")
            appendLog("=======================================================")

            lifecycleScope.launch(Dispatchers.IO) {
                val installer = HeadUnitInstaller(
                    context = applicationContext,
                    host = ip,
                    password = pass,
                    network = lastDiscoveredNetwork,
                    localAddress = lastDiscoveredLocalAddress,
                    onProgress = { msg, pct ->
                        lifecycleScope.launch(Dispatchers.Main) {
                            appendLog("[${pct.toInt()}%] $msg")
                            binding.progressBar.progress = pct.toInt()
                            binding.tvProgressStatus.text = msg
                        }
                    }
                )
                val result = installer.rebootHeadUnit(waitForRecovery = true)
                withContext(Dispatchers.Main) {
                    setUiEnabled(true)
                    binding.progressBar.visibility = View.GONE
                    binding.tvProgressStatus.visibility = View.GONE
                    appendLog(if (result.success) "\n>>> ГОТОВО: ${result.message} <<<" else "\n>>> ВНИМАНИЕ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, result.message, Toast.LENGTH_LONG).show()
                }
            }
        }

        binding.btnUninstallSelected.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            val selected = getSelectedPackages()
            runBackgroundOperation("Удаление выбранных плагинов") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.uninstallPackages(selected)
            }
        }

        // =========================================================================
        // BUTTON 2A & 2B: DEDICATED SXDRIVE PLUGIN INSTALLATION (F and G Series)
        // =========================================================================
        binding.btnInstallF.setOnClickListener {
            startPluginInstallation("F")
        }

        binding.btnInstallG.setOnClickListener {
            startPluginInstallation("G")
        }

        // Check Plugin Status on Head Unit
        binding.btnCheckAppStatus.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Статус плагина sxDrive на ГУ") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.checkAppStatus()
            }
        }

        // Uninstall Plugin from Head Unit
        binding.btnUninstallApp.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Удаление плагина sxDrive с ГУ") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.uninstallApp()
            }
        }

        // =========================================================================
        // BUTTON 3: WIRED CARPLAY (USB) INSTALLATION & MANAGEMENT
        // =========================================================================
        binding.btnInstallCarPlay.setOnClickListener {
            startCarPlayInstallation(null, null)
        }

        binding.btnInstallCarPlayCustom.setOnClickListener {
            pickCarPlayTarLauncher.launch(arrayOf("application/x-tar", "application/octet-stream", "*/*"))
        }

        binding.btnCheckCarPlayStatus.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Статус CarPlay (USB) и MFi на ГУ") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                val out = installer.checkCarPlayStatus()
                try {
                    java.io.File(filesDir, "last_carplay_status.log").writeText(out)
                } catch (_: Exception) {}
                out
            }
        }

        binding.btnResetBtGpio.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Сброс Bluetooth (GPIO 219)") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.resetBluetoothGpio219()
            }
        }

        binding.btnUninstallCarPlay.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Удаление CarPlay (USB) с ГУ") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.uninstallCarPlayApp()
            }
        }

        // =========================================================================
        // BUTTON 4: WIRELESS ANDROID AUTO (AA-ENTRYNAV) INSTALLATION & MANAGEMENT
        // =========================================================================
        binding.btnInstallAA.setOnClickListener {
            startAAInstallation(null, null)
        }

        binding.btnInstallAACustom.setOnClickListener {
            pickAATarLauncher.launch(arrayOf("application/x-tar", "application/octet-stream", "*/*"))
        }

        binding.btnCheckAAStatus.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Статус AA-EntryNav на ГУ") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.checkAAEntryNavStatus()
            }
        }

        binding.btnUninstallAA.setOnClickListener {
            val ip = getTargetIp() ?: return@setOnClickListener
            runBackgroundOperation("Удаление AA-EntryNav с ГУ") {
                val installer = HeadUnitInstaller(applicationContext, ip, getPassword(), lastDiscoveredNetwork, lastDiscoveredLocalAddress)
                installer.uninstallAAEntryNavApp()
            }
        }
    }

    private fun getSelectedPackages(): List<PackageSpec> {
        val list = mutableListOf<PackageSpec>()
        if (binding.cbAAEntryNav.isChecked) list.add(HeadUnitPackages.aaEntryNav)
        if (binding.cbCarPlay.isChecked) list.add(HeadUnitPackages.carPlay)
        if (binding.cbSxDriveG.isChecked) list.add(HeadUnitPackages.sxDrive("G"))
        if (binding.cbSxDriveF.isChecked) list.add(HeadUnitPackages.sxDrive("F"))
        return list
    }

    private fun getTargetIp(): String? {
        val ip = binding.etIpAddress.text.toString().trim()
        if (ip.isEmpty()) {
            Toast.makeText(this, "Введите IP адрес!", Toast.LENGTH_SHORT).show()
            return null
        }
        return ip
    }

    private fun getPassword(): String {
        val pass = binding.etPassword.text.toString().trim()
        return if (pass.isEmpty()) "Entry0?Evo!1" else pass
    }

    private fun runBackgroundOperation(title: String, block: suspend () -> String) {
        setUiEnabled(false)
        binding.progressBar.visibility = View.VISIBLE
        appendLog("\n--- [$title] ---")

        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val output = block()
                withContext(Dispatchers.Main) {
                    appendLog(output)
                }
            } catch (e: Exception) {
                withContext(Dispatchers.Main) {
                    appendLog("ОШИБКА: ${e.message}")
                    Toast.makeText(this@MainActivity, "Ошибка: ${e.message}", Toast.LENGTH_SHORT).show()
                }
            } finally {
                withContext(Dispatchers.Main) {
                    setUiEnabled(true)
                    binding.progressBar.visibility = View.GONE
                }
            }
        }
    }

    private fun appendLog(msg: String) {
        val time = timeFormat.format(Date())
        val formatted = "[$time] $msg\n"
        binding.tvConsole.append(formatted)
        binding.scrollLog.post {
            binding.scrollLog.fullScroll(View.FOCUS_DOWN)
        }
    }

    private fun startPluginInstallation(series: String) {
        val ip = getTargetIp() ?: return
        val pass = getPassword()
        val seriesTitle = if (series == "F") "F-КУЗОВ" else "G-КУЗОВ"

        setUiEnabled(false)
        binding.progressBar.visibility = View.VISIBLE
        binding.tvProgressStatus.visibility = View.VISIBLE
        binding.progressBar.progress = 0
        appendLog("\n=======================================================")
        appendLog("📦 КНОПКА 2: УСТАНОВКА ПЛАГИНА SXDRIVE ($seriesTitle) НА $ip")
        appendLog("Метод: CallMeLewis (SFTP -> setup.sh check -> install -> restart iDrive)")
        appendLog("=======================================================")

        lifecycleScope.launch(Dispatchers.IO) {
            val installer = HeadUnitInstaller(
                context = applicationContext,
                host = ip,
                password = pass,
                onProgress = { msg, pct ->
                    lifecycleScope.launch(Dispatchers.Main) {
                        appendLog("[${pct.toInt()}%] $msg")
                        binding.progressBar.progress = pct.toInt()
                        binding.tvProgressStatus.text = msg
                    }
                }
            )

            val result = installer.installSxDriveApp(series)

            withContext(Dispatchers.Main) {
                setUiEnabled(true)
                binding.progressBar.visibility = View.GONE
                binding.tvProgressStatus.visibility = View.GONE

                if (result.success) {
                    appendLog("\n>>> УСПЕХ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, "Плагин sxDrive ($seriesTitle) успешно установлен в iDrive!", Toast.LENGTH_LONG).show()
                } else {
                    appendLog("\n>>> СБОЙ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, "Ошибка: ${result.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun resolveDisplayName(uri: Uri): String? {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) {
                val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0) return cursor.getString(idx)
            }
        }
        return uri.lastPathSegment
    }

    private fun startCarPlayInstallation(customUri: Uri?, customFileName: String?) {
        val ip = getTargetIp() ?: return
        val pass = getPassword()

        setUiEnabled(false)
        binding.progressBar.visibility = View.VISIBLE
        binding.tvProgressStatus.visibility = View.VISIBLE
        binding.progressBar.progress = 0
        appendLog("\n=======================================================")
        appendLog("🍎 КНОПКА 3: УСТАНОВКА CARPLAY (USB) НА $ip")
        appendLog("Источник: ${customFileName ?: "встроенный carplay-entrynav-0.1.0-armhf.tar"}")
        appendLog("=======================================================")

        lifecycleScope.launch(Dispatchers.IO) {
            val installer = HeadUnitInstaller(
                context = applicationContext,
                host = ip,
                password = pass,
                onProgress = { msg, pct ->
                    lifecycleScope.launch(Dispatchers.Main) {
                        appendLog("[${pct.toInt()}%] $msg")
                        binding.progressBar.progress = pct.toInt()
                        binding.tvProgressStatus.text = msg
                    }
                }
            )

            val result = installer.installCarPlayApp(customUri, customFileName)

            withContext(Dispatchers.Main) {
                setUiEnabled(true)
                binding.progressBar.visibility = View.GONE
                binding.tvProgressStatus.visibility = View.GONE

                if (result.success) {
                    appendLog("\n>>> УСПЕХ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, "CarPlay (USB) установлен в iDrive!", Toast.LENGTH_LONG).show()
                } else {
                    appendLog("\n>>> СБОЙ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, "Ошибка: ${result.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun startAAInstallation(customUri: Uri?, customFileName: String?) {
        val ip = getTargetIp() ?: return
        val pass = getPassword()

        setUiEnabled(false)
        binding.progressBar.visibility = View.VISIBLE
        binding.tvProgressStatus.visibility = View.VISIBLE
        binding.progressBar.progress = 0
        appendLog("\n=======================================================")
        appendLog("🤖 КНОПКА 4: УСТАНОВКА AA-ENTRYNAV (ANDROID AUTO) НА $ip")
        appendLog("Источник: ${customFileName ?: "встроенный aa-entrynav-0.1.8-armhf.tar"}")
        appendLog("=======================================================")

        lifecycleScope.launch(Dispatchers.IO) {
            val installer = HeadUnitInstaller(
                context = applicationContext,
                host = ip,
                password = pass,
                network = lastDiscoveredNetwork,
                localAddress = lastDiscoveredLocalAddress,
                onProgress = { msg, pct ->
                    lifecycleScope.launch(Dispatchers.Main) {
                        appendLog("[${pct.toInt()}%] $msg")
                        binding.progressBar.progress = pct.toInt()
                        binding.tvProgressStatus.text = msg
                    }
                }
            )

            val result = installer.installAAEntryNavApp(customUri, customFileName)

            withContext(Dispatchers.Main) {
                setUiEnabled(true)
                binding.progressBar.visibility = View.GONE
                binding.tvProgressStatus.visibility = View.GONE

                if (result.success) {
                    appendLog("\n>>> УСПЕХ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, "AA-EntryNav установлен в iDrive!", Toast.LENGTH_LONG).show()
                } else {
                    appendLog("\n>>> СБОЙ: ${result.message} <<<")
                    Toast.makeText(this@MainActivity, "Ошибка: ${result.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun setUiEnabled(enabled: Boolean) {
        binding.btnActivateSsh.isEnabled = enabled
        binding.btnCheckSsh.isEnabled = enabled
        binding.btnCheckCompatibility.isEnabled = enabled
        binding.btnInstallSelected.isEnabled = enabled
        binding.btnRebootHu.isEnabled = enabled
        binding.btnUninstallSelected.isEnabled = enabled
        binding.cbAAEntryNav.isEnabled = enabled
        binding.cbCarPlay.isEnabled = enabled
        binding.cbSxDriveG.isEnabled = enabled
        binding.cbSxDriveF.isEnabled = enabled
        binding.btnInstallF.isEnabled = enabled
        binding.btnInstallG.isEnabled = enabled
        binding.btnCheckAppStatus.isEnabled = enabled
        binding.btnUninstallApp.isEnabled = enabled
        binding.btnInstallCarPlay.isEnabled = enabled
        binding.btnInstallCarPlayCustom.isEnabled = enabled
        binding.btnCheckCarPlayStatus.isEnabled = enabled
        binding.btnResetBtGpio.isEnabled = enabled
        binding.btnUninstallCarPlay.isEnabled = enabled
        binding.btnInstallAA.isEnabled = enabled
        binding.btnInstallAACustom.isEnabled = enabled
        binding.btnCheckAAStatus.isEnabled = enabled
        binding.btnUninstallAA.isEnabled = enabled
        binding.btnEnetPreset.isEnabled = enabled
        binding.btnBenchPreset.isEnabled = enabled
        binding.etIpAddress.isEnabled = enabled
        binding.etPassword.isEnabled = enabled
    }
}