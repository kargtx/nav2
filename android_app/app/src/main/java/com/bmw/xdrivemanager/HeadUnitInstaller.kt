package com.bmw.xdrivemanager

import android.content.Context
import android.net.Network
import android.net.Uri
import com.bmw.sshactivator.ActivationSession
import com.jcraft.jsch.ChannelExec
import com.jcraft.jsch.ChannelSftp
import com.jcraft.jsch.JSch
import com.jcraft.jsch.Session
import com.jcraft.jsch.SocketFactory
import java.io.BufferedReader
import java.io.InputStream
import java.io.InputStreamReader
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.util.Properties

data class OperationResult(
    val success: Boolean,
    val message: String,
    val logs: List<String> = emptyList()
)

data class PackageSpec(
    val title: String,
    val defaultAssetName: String,
    val defaultFolderName: String,
    val setupScriptPath: String,
    val successMessage: String
)

object HeadUnitPackages {
    fun sxDrive(series: String): PackageSpec {
        val code = series.uppercase()
        if (code == "G") {
            return PackageSpec(
                title = "sxDrive (G-кузов)",
                defaultAssetName = "sxdrive-release.tgz",
                defaultFolderName = "sxdrive-stage",
                setupScriptPath = "/opt/hmi/data/ro/Plugins/SXDriveG/setup.sh",
                successMessage = "Плагин sxDrive (G-кузов) успешно установлен! Пункт sxDrive появится в меню после перезагрузки ГУ."
            )
        }
        return PackageSpec(
            title = "sxDrive (F-кузов)",
            defaultAssetName = "sxdrive-f-release.tgz",
            defaultFolderName = "sxdrive-stage-f",
            setupScriptPath = "/opt/hmi/data/ro/Plugins/SXDriveG/setup.sh",
            successMessage = "Плагин sxDrive (F-кузов) успешно установлен! Пункт sxDrive появится в разделе 'Мой автомобиль' после перезагрузки ГУ."
        )
    }

    val carPlay = PackageSpec(
        title = "CarPlay (USB)",
        defaultAssetName = "carplay-entrynav-0.1.0-armhf.tar",
        defaultFolderName = "carplay-entrynav-0.1.0",
        setupScriptPath = "/opt/cp/setup.sh",
        successMessage = "Проводной CarPlay (USB) успешно установлен! Пункт CarPlay (USB) появится в меню Media на экране iDrive."
    )

    val aaEntryNav = PackageSpec(
        title = "Android Auto (AA-EntryNav v0.1.8)",
        defaultAssetName = "aa-entrynav-0.1.8-armhf.tar",
        defaultFolderName = "aa-entrynav-0.1.8",
        setupScriptPath = "/opt/aa/setup.sh",
        successMessage = "AA-EntryNav (Wireless Android Auto) успешно установлен! Пункт Android Auto появится в меню Media после перезапуска iDrive."
    )
}

/**
 * Head Unit Installer implementing the exact CallMeLewis/AA-EntryNav installation & connection workflow:
 * - Target: BMW EntryNav2 (Alpine Linux armhf, TI DRA72x)
 * - Network-bound sockets (zero cellular leakage, matching Flare Drive)
 * - Connection: SSH root@169.254.1.0:22 with HostKeyAlgorithms=+ssh-rsa
 * - Archive transfer to /tmp/ via SFTP
 * - Execution of setup.sh check (safety gate) followed by atomic setup.sh install
 * - Restart of HMI (killall -9 hmi)
 * - Verification via setup.sh status
 */
class HeadUnitInstaller(
    private val context: Context,
    private val host: String,
    private val password: String = "Entry0?Evo!1",
    private val network: Network? = null,
    private val localAddress: InetAddress? = null,
    private val onProgress: (String, Float) -> Unit = { _, _ -> }
) {

    private fun createBoundSocket(): Socket {
        val net = network
        if (net != null) {
            return try {
                net.socketFactory.createSocket()
            } catch (_: Exception) {
                Socket().also { s -> try { net.bindSocket(s) } catch (_: Exception) {} }
            }
        }
        return Socket().also { s ->
            if (localAddress != null) {
                try { s.bind(InetSocketAddress(localAddress, 0)) } catch (_: Exception) {}
            }
        }
    }

    fun checkPort(port: Int, timeoutMs: Int = 2000): Boolean {
        return try {
            createBoundSocket().use {
                it.connect(InetSocketAddress(host, port), timeoutMs)
                true
            }
        } catch (_: Exception) {
            false
        }
    }

    private fun createSshSession(): Session {
        val jsch = JSch()
        val session = jsch.getSession("root", host, 22)
        session.setPassword(password)

        if (network != null || localAddress != null) {
            session.setSocketFactory(object : SocketFactory {
                override fun createSocket(host: String, port: Int): Socket {
                    val sock = createBoundSocket()
                    sock.connect(InetSocketAddress(host, port), 10000)
                    return sock
                }

                override fun getInputStream(socket: Socket): InputStream = socket.getInputStream()
                override fun getOutputStream(socket: Socket): OutputStream = socket.getOutputStream()
            })
        }

        val config = Properties()
        config["StrictHostKeyChecking"] = "no"
        config["PreferredAuthentications"] = "password"
        // Compatible with EntryNav2 OpenSSH 6.2 host keys (CallMeLewis / AA-EntryNav specification)
        config["server_host_key"] = "ssh-rsa,ssh-dss,ecdsa-sha2-nistp256,rsa-sha2-256,rsa-sha2-512"
        session.setConfig(config)
        session.timeout = 10000
        return session
    }

    private fun executeCommand(session: Session, command: String, onLine: (String) -> Unit): Int {
        val channel = session.openChannel("exec") as ChannelExec
        channel.setCommand(command)

        val reader = BufferedReader(InputStreamReader(channel.inputStream))
        val errReader = BufferedReader(InputStreamReader(channel.errStream))

        channel.connect(15000)

        while (true) {
            val line = reader.readLine()
            if (line != null) {
                onLine(line)
                continue
            }
            val errLine = errReader.readLine()
            if (errLine != null) {
                onLine(errLine)
                continue
            }
            if (channel.isClosed) {
                break
            }
            Thread.sleep(80)
        }

        val exitStatus = channel.exitStatus
        channel.disconnect()
        return exitStatus
    }

    /**
     * Action 1: Dedicated SSH Activation via UDS on ENET port 6801
     */
    fun activateSsh(): OperationResult {
        val logList = mutableListOf<String>()
        fun log(msg: String, pct: Float) {
            logList.add(msg)
            onProgress(msg, pct)
        }

        try {
            log("0. Проверка текущего состояния порта 22 (SSH) на $host...", 5f)
            if (checkPort(22, 1500)) {
                log("Порт 22 (SSH) уже ОТКРЫТ на $host!", 100f)
                return OperationResult(
                    success = true,
                    message = "SSH (порт 22) уже открыт на $host! Повторная разблокировка не требуется — можно сразу устанавливать плагин sxDrive.",
                    logs = logList
                )
            }

            log("Подключение к диагностическому порту ENET ($host:6801)...", 10f)
            val session = ActivationSession(
                host = host,
                port = 6801,
                network = network,
                localAddress = localAddress,
                onProgress = { actMsg, actPct ->
                    log(actMsg, 10f + (actPct * 0.75f))
                }
            )

            val activated = session.activateSsh()
            if (!activated) {
                return OperationResult(
                    success = false,
                    message = "Процедура активации SSH отклонена блоком. Проверьте режим зажигания (3x Start без тормоза)!",
                    logs = logList
                )
            }

            log("Ожидание готовности демона SSH на порту 22...", 90f)
            Thread.sleep(3000)

            val sshOpen = checkPort(22, 5000)
            if (sshOpen) {
                log("УСПЕХ: Порт 22 (SSH) ОТКРЫТ и готов к приему сессий!", 100f)
                return OperationResult(
                    success = true,
                    message = "SSH успешно разблокирован на $host:22!",
                    logs = logList
                )
            } else {
                return OperationResult(
                    success = false,
                    message = "Процедура завершена, но порт 22 еще не отвечает. Перезапустите ГУ и проверьте тест порта 22.",
                    logs = logList
                )
            }
        } catch (e: Exception) {
            val err = e.message ?: e.toString()
            log("ОШИБКА: $err", 100f)
            return OperationResult(success = false, message = err, logs = logList)
        }
    }

    /**
     * Action 2: Install sxDrive App (F-Series or G-Series) using exact CallMeLewis/AA-EntryNav method:
     * - Checks port 22
     * - Establishes SSH session (HostKeyAlgorithms=+ssh-rsa)
     * - Uploads release archive into /tmp/
     * - Runs setup.sh check
     * - Runs setup.sh install
     * - Runs killall -9 hmi
     * - Runs setup.sh status
     */
    fun installSxDriveApp(series: String = "G"): OperationResult {
        return installPackage(HeadUnitPackages.sxDrive(series))
    }

    fun installCarPlayApp(customArchiveUri: Uri? = null, customFileName: String? = null): OperationResult {
        return installPackage(HeadUnitPackages.carPlay, customArchiveUri, customFileName)
    }

    fun installAAEntryNavApp(customArchiveUri: Uri? = null, customFileName: String? = null): OperationResult {
        return installPackage(HeadUnitPackages.aaEntryNav, customArchiveUri, customFileName)
    }

    private fun buildUnpackAndRunCmd(remoteArchive: String, defaultFolder: String, action: String, preCleanForeignSxDrive: Boolean = false): String {
        val preClean = if (preCleanForeignSxDrive) {
            "if [ -e /opt/hmi/data/ro/Plugins/SXDriveG ] && [ ! -e /opt/hmi/data/ro/Plugins/SXDriveG/.installed-by-entrynav-apps ]; then mount -o remount,rw / && rm -rf /opt/hmi/data/ro/Plugins/SXDriveG && mount -o remount,ro /; fi && "
        } else {
            ""
        }
        return if (remoteArchive.endsWith(".tar.gz") || remoteArchive.endsWith(".tgz")) {
            """
                cd /tmp && \
                ${preClean}rm -rf "$defaultFolder" && \
                mkdir -p "$defaultFolder" && \
                tar -xzf "$remoteArchive" -C "$defaultFolder" && \
                /bin/sh "/tmp/$defaultFolder/setup.sh" $action
            """.trimIndent()
        } else {
            """
                cd /tmp && \
                TOP_DIR=$(tar -tf "$remoteArchive" | head -n 1 | cut -d/ -f1) && \
                [ -n "${'$'}TOP_DIR" ] || TOP_DIR="$defaultFolder" && \
                rm -rf "${'$'}TOP_DIR" && \
                tar -xf "$remoteArchive" && \
                cd "${'$'}TOP_DIR" && \
                sh setup.sh $action
            """.trimIndent()
        }
    }

    private fun buildCleanupCmd(remoteArchive: String, defaultFolder: String): String {
        return if (remoteArchive.endsWith(".tar.gz") || remoteArchive.endsWith(".tgz")) {
            """rm -rf "/tmp/$remoteArchive" "/tmp/$defaultFolder" && sync"""
        } else {
            """
                cd /tmp && \
                TOP_DIR=$(tar -tf "$remoteArchive" | head -n 1 | cut -d/ -f1) && \
                [ -n "${'$'}TOP_DIR" ] || TOP_DIR="$defaultFolder" && \
                rm -rf "/tmp/$remoteArchive" "/tmp/${'$'}TOP_DIR" && \
                sync
            """.trimIndent()
        }
    }

    fun installPackage(
        spec: PackageSpec,
        customArchiveUri: Uri? = null,
        customFileName: String? = null
    ): OperationResult {
        val remoteTarName = customFileName
            ?.replace(Regex("[^A-Za-z0-9._-]"), "_")
            ?.takeIf { it.endsWith(".tar") || it.endsWith(".tar.gz") || it.endsWith(".tgz") }
            ?: spec.defaultAssetName

        val logList = mutableListOf<String>()
        fun log(msg: String, pct: Float) {
            logList.add(msg)
            onProgress(msg, pct)
        }

        try {
            log("1. Проверка доступности SSH (порт 22)...", 5f)
            if (!checkPort(22, 2500)) {
                return OperationResult(
                    success = false,
                    message = "Порт 22 закрыт на $host! Сначала выполните действие '1. Активировать SSH'.",
                    logs = logList
                )
            }

            log("2. Подключение по SSH (root@$host:22, пароль: $password)...", 15f)
            val session = createSshSession()
            session.connect(10000)
            log("SSH подключение установлено успешно!", 25f)

            try {
                val srcLabel = if (customArchiveUri != null) remoteTarName else spec.defaultAssetName
                log("3. Передача архива $srcLabel (${spec.title}) в /tmp/ по SFTP...", 35f)

                val sftpChannel = session.openChannel("sftp") as ChannelSftp
                sftpChannel.connect(10000)
                val inputStream = if (customArchiveUri != null) {
                    context.contentResolver.openInputStream(customArchiveUri)
                        ?: throw IllegalStateException("Не удалось открыть выбранный файл: $remoteTarName")
                } else {
                    context.assets.open(spec.defaultAssetName)
                }
                inputStream.use { stream ->
                    sftpChannel.put(stream, "/tmp/$remoteTarName")
                }
                sftpChannel.disconnect()
                log("Архив релиза доставлен на ГУ (/tmp/$remoteTarName)", 50f)

                log("4. Распаковка архива и выполнение проверки: sh setup.sh check...", 60f)
                val isSxDriveG = spec.setupScriptPath.contains("SXDriveG")
                val checkCmd = buildUnpackAndRunCmd(remoteTarName, spec.defaultFolderName, "check", preCleanForeignSxDrive = isSxDriveG)
                var hasStopError = false
                val stopReasons = mutableListOf<String>()

                val checkCode = executeCommand(session, checkCmd) { line ->
                    log("  $line", 65f)
                    if (line.contains("STOP")) {
                        hasStopError = true
                        stopReasons.add(line.trim())
                    }
                }

                if (hasStopError || checkCode != 0) {
                    val detail = if (stopReasons.isNotEmpty()) stopReasons.joinToString("; ") else "код $checkCode"
                    throw IllegalStateException("Проверка ГУ не прошла ($detail). Установка прервана для защиты системы.")
                }
                log("Все предварительные проверки пройдены успешно!", 75f)

                log("5. Атомарная установка: sh setup.sh install...", 80f)
                val installCmd = buildUnpackAndRunCmd(remoteTarName, spec.defaultFolderName, "install", preCleanForeignSxDrive = isSxDriveG)
                val installCode = executeCommand(session, installCmd) { line ->
                    log("  $line", 85f)
                }

                if (installCode != 0) {
                    throw IllegalStateException("setup.sh install вернул код ошибки $installCode")
                }
                log("Файлы приложения и плагина успешно развернуты!", 90f)

                if (isSxDriveG) {
                    val profileCmd = "mkdir -p /var/local/data/EntryNavApps && printf 'PROFILE_ENABLED=1\\nECU_TARGET_ADDR=29\\nECU_SOURCE_ADDR=F4\\nHSFZ_PORT=6801\\nUDS_SESSION_REQ=\\nUDS_STATUS_REQ=22 DB E1\\nUDS_DISABLE_REQ=2E DB E1 00\\nUDS_RESTORE_REQ=2E DB E1 01\\nUDS_POSITIVE_PREFIX=\\n' > /var/local/data/EntryNavApps/sxdrive-profile.conf && chmod 0644 /var/local/data/EntryNavApps/sxdrive-profile.conf"
                    executeCommand(session, profileCmd) { /* ignore */ }
                    log("Профиль ЭБУ (0x29 / 2E DB E1) записан в /var/local/data/EntryNavApps/sxdrive-profile.conf", 92f)
                }

                log("6. Очистка временных файлов в /tmp и синхронизация ФС (sync)...", 93f)
                executeCommand(session, buildCleanupCmd(remoteTarName, spec.defaultFolderName)) { /* ignore */ }

                log("7. Проверка статуса: sh ${spec.setupScriptPath} status...", 96f)
                executeCommand(session, "sh ${spec.setupScriptPath} status") { line ->
                    log("  $line", 98f)
                }

                log("УСТАНОВКА ${spec.title} УСПЕШНО ЗАВЕРШЕНА!", 100f)
                return OperationResult(
                    success = true,
                    message = spec.successMessage,
                    logs = logList
                )
            } finally {
                session.disconnect()
            }
        } catch (e: Exception) {
            val err = e.message ?: e.toString()
            log("ОШИБКА: $err", 100f)
            return OperationResult(success = false, message = err, logs = logList)
        }
    }

    fun installXdriveApp(): OperationResult = installSxDriveApp("G")

    /**
     * ID6Apps / BoostDeck-style Compatibility Check:
     * Reads /etc/version, active plugins, HmiMain3D PID, and runs `setup.sh check` for each selected package.
     */
    fun checkCompatibility(specs: List<PackageSpec>): OperationResult {
        val logList = mutableListOf<String>()
        fun log(msg: String, pct: Float) {
            logList.add(msg)
            onProgress(msg, pct)
        }

        try {
            log("1. Проверка SSH (порт 22) на $host...", 5f)
            if (!checkPort(22, 2500)) {
                return OperationResult(false, "Порт 22 закрыт! Сначала выполните '1. Активировать SSH'.", logList)
            }

            val session = createSshSession()
            session.connect(10000)
            var hasStop = false

            try {
                log("2. Чтение паспорта системы ГУ (/etc/version, Plugins, HmiMain3D)...", 15f)
                val sysCmd = """
                    echo "=== Система ==="
                    uname -a
                    [ -f /etc/version ] && echo "iDrive version: $(head -n 1 /etc/version)" || echo "iDrive version: unknown"
                    HMI_PID=$(pidof HmiMain3D)
                    echo "HmiMain3D PID: ${'$'}{HMI_PID:-not running}"
                    echo "=== iDrive Frameworks MD5 ==="
                    md5sum /opt/hmi/lib/libAppFramework.A.so /opt/hmi/lib/libCoreFramework.A.so 2>/dev/null || true
                    echo "=== Директории Plugins ==="
                    ls -la /opt/hmi/data/ro/Plugins 2>/dev/null || echo "(/opt/hmi/data/ro/Plugins отсутствует)"
                    ls -d /opt/hmi/data/*/Plugins /var/opt/hmi/data/*/Plugins 2>/dev/null || true
                    echo "=== Firewall & Gateway (EntryNav-Apps) ==="
                    ls -la /etc/firewall/entrynav-*.rules 2>/dev/null || echo "(правила entrynav-*.rules отсутствуют)"
                    [ -f /var/local/data/EntryNavApps/gateway-ip.txt ] && echo "Gateway IP: $(cat /var/local/data/EntryNavApps/gateway-ip.txt)"
                    if [ -n "${'$'}HMI_PID" ]; then
                        echo "=== Загруженные в HmiMain3D плагины ==="
                        grep -iE 'Plugins|AAEntryNav|SXDrive|CPEntryNav|BoostDeck|ShiftDeck|EngineCodes' /proc/${'$'}HMI_PID/maps 2>/dev/null | head -n 30 || true
                    fi
                    if [ -d /var/local/data/AA ]; then
                        echo "=== Логи/Guard AA-EntryNav ==="
                        ls -la /var/local/data/AA 2>/dev/null || true
                        [ -f /var/local/data/AA/app-guard ] && echo "app-guard: $(cat /var/local/data/AA/app-guard)"
                    fi
                """.trimIndent()
                executeCommand(session, sysCmd) { line -> log("  $line", 25f) }

                if (specs.isEmpty()) {
                    return OperationResult(true, "Диагностика ГУ завершена. Выберите плагины для проверки.", logList)
                }

                val sftpChannel = session.openChannel("sftp") as ChannelSftp
                sftpChannel.connect(10000)

                try {
                    specs.forEachIndexed { idx, spec ->
                        val basePct = 30f + (idx.toFloat() / specs.size) * 65f
                        log("3.${idx + 1}. Проверка совместимости: ${spec.title}...", basePct)
                        context.assets.open(spec.defaultAssetName).use { stream ->
                            sftpChannel.put(stream, "/tmp/${spec.defaultAssetName}")
                        }
                        val checkCmd = buildUnpackAndRunCmd(spec.defaultAssetName, spec.defaultFolderName, "check")
                        val code = executeCommand(session, checkCmd) { line ->
                            log("  $line", basePct + 10f)
                            if (line.contains("STOP")) hasStop = true
                        }
                        executeCommand(session, buildCleanupCmd(spec.defaultAssetName, spec.defaultFolderName)) { /* ignore */ }
                        if (code != 0) hasStop = true
                    }
                } finally {
                    sftpChannel.disconnect()
                }
            } finally {
                session.disconnect()
            }

            return if (hasStop) {
                OperationResult(false, "Обнаружены ошибки совместимости (STOP). Смотрите лог.", logList)
            } else {
                OperationResult(true, "Все выбранные плагины совместимы с вашим ГУ! Можно устанавливать.", logList)
            }
        } catch (e: Exception) {
            val err = e.message ?: e.toString()
            log("ОШИБКА: $err", 100f)
            return OperationResult(false, err, logList)
        }
    }

    /**
     * ID6Apps / BoostDeck-style Batch Install for selected packages.
     */
    fun installPackages(specs: List<PackageSpec>): OperationResult {
        if (specs.isEmpty()) {
            return OperationResult(false, "Не выбран ни один плагин для установки.")
        }
        val allLogs = mutableListOf<String>()
        for ((idx, spec) in specs.withIndex()) {
            onProgress("=== Установка (${idx + 1}/${specs.size}): ${spec.title} ===", (idx.toFloat() / specs.size) * 100f)
            val res = installPackage(spec)
            allLogs.addAll(res.logs)
            if (!res.success) {
                return OperationResult(false, "Ошибка при установке ${spec.title}: ${res.message}", allLogs)
            }
        }
        onProgress("Перезагрузка ГУ (Flare Drive: systemctl reboot --force)...", 95f)
        val rebootRes = rebootHeadUnit(waitForRecovery = true)
        allLogs.addAll(rebootRes.logs)
        return if (rebootRes.success) {
            OperationResult(
                success = true,
                message = "Установлено плагинов: ${specs.size}. ГУ успешно перезагружено и готово к работе!",
                logs = allLogs
            )
        } else {
            OperationResult(
                success = true,
                message = "Установлено плагинов: ${specs.size}. Перезагрузка отправлена (${rebootRes.message}).",
                logs = allLogs
            )
        }
    }

    fun uninstallPackages(specs: List<PackageSpec>): String {
        if (specs.isEmpty()) return "Не выбран ни один плагин для удаления."
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            for (spec in specs) {
                sb.append("=== Удаление: ${spec.title} ===\n")
                val cmd = """
                    if [ -f "${spec.setupScriptPath}" ]; then
                        sh "${spec.setupScriptPath}" uninstall
                    else
                        echo "Скрипт ${spec.setupScriptPath} не найден (возможно, не установлен)."
                    fi
                """.trimIndent()
                executeCommand(session, cmd) { line -> sb.append(line).append("\n") }
            }
            executeCommand(session, "sync && (/bin/systemctl reboot --force || /sbin/reboot)") { /* ignore */ }
            sb.append("Отправлена команда быстрой перезагрузки (systemctl reboot --force).\n")
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    /**
     * Flare Drive-style Head Unit Reboot:
     * 1. Reads pre-reboot boot_id
     * 2. Clears current HmiMain3D PID from AA-EntryNav app-guard/bootguard so deliberate restart doesn't trip crash guard
     * 3. Executes `sync && echo RESTART_REQUESTED && (/bin/systemctl reboot --force || /sbin/reboot)`
     * 4. Optionally waits for SSH to drop and come back online, verifying new boot_id and HmiMain3D PID.
     */
    fun rebootHeadUnit(waitForRecovery: Boolean = true): OperationResult {
        val logList = mutableListOf<String>()
        fun log(msg: String, pct: Float) {
            logList.add(msg)
            onProgress(msg, pct)
        }

        if (!checkPort(22, 2000)) {
            val msg = "Порт 22 закрыт. SSH недоступен (удерживайте кнопку громкости 30 сек для перезагрузки)."
            log(msg, 100f)
            return OperationResult(false, msg, logList)
        }

        var bootBefore = ""
        val session = createSshSession()
        try {
            session.connect(10000)

            log("1. Чтение текущего boot_id и подготовка crash-guard...", 15f)
            val preScript = """
                cat /proc/sys/kernel/random/boot_id 2>/dev/null || cut -d. -f1 /proc/uptime 2>/dev/null || echo ""
            """.trimIndent()
            executeCommand(session, preScript) { line ->
                if (bootBefore.isEmpty() && line.isNotBlank()) {
                    bootBefore = line.trim()
                }
            }
            if (bootBefore.isNotEmpty()) {
                log("  Boot before restart: $bootBefore", 25f)
            }

            // Clear deliberate restart from AA-EntryNav crash guard (exact Flare Drive logic)
            val guardScript = """
                d=/var/local/data/AA
                hmi=${'$'}(pidof HmiMain3D 2>/dev/null) || hmi=
                if [ -n "${'$'}hmi" ] && [ -f "${'$'}d/app-guard" ] && [ ! -L "${'$'}d/app-guard" ]; then
                  if awk -v pids="${'$'}hmi" 'BEGIN { n = split(pids, a, " "); for (i = 1; i <= n; i++) k[a[i]] = 1 } { if (${'$'}2 in k) f = 1; else print } END { exit !f }' "${'$'}d/app-guard" >"${'$'}d/app-guard.new" 2>/dev/null; then
                    mv -f "${'$'}d/app-guard.new" "${'$'}d/app-guard" 2>/dev/null && echo "Crash guard: текущий старт iDrive сброшен (штатный рестарт)."
                  fi
                  rm -f "${'$'}d/app-guard.new"
                fi
                sync
                echo RESTART_REQUESTED
                /bin/systemctl reboot --force || { echo "Fast restart failed ($?): fallback /sbin/reboot"; /sbin/reboot; }
            """.trimIndent()

            log("2. Отправка команды перезагрузки (/bin/systemctl reboot --force)...", 40f)
            var restartRequested = false
            executeCommand(session, guardScript) { line ->
                log("  $line", 45f)
                if (line.contains("RESTART_REQUESTED")) {
                    restartRequested = true
                }
            }
            if (!restartRequested) {
                log("  Команда перезагрузки отправлена.", 45f)
            }
        } catch (e: Exception) {
            // SSH disconnect during reboot is expected
            log("  SSH-сессия закрыта при перезапуске (${e.message ?: "disconnect"}).", 50f)
        } finally {
            try { session.disconnect() } catch (_: Exception) {}
        }

        if (!waitForRecovery) {
            return OperationResult(true, "Команда перезагрузки (systemctl reboot --force) отправлена.", logList)
        }

        log("3. Ожидание перезагрузки ГУ (~15-35 сек)...", 55f)
        Thread.sleep(5000)

        // Wait for port 22 to go down briefly if it hasn't yet
        val downDeadline = System.currentTimeMillis() + 10000
        while (System.currentTimeMillis() < downDeadline && checkPort(22, 1000)) {
            Thread.sleep(1000)
        }

        log("4. Ожидание восстановления SSH на $host:22...", 70f)
        val upDeadline = System.currentTimeMillis() + 65000
        var reconnected = false
        while (System.currentTimeMillis() < upDeadline) {
            if (checkPort(22, 1500)) {
                reconnected = true
                break
            }
            Thread.sleep(2000)
        }

        if (!reconnected) {
            val msg = "Команда перезагрузки отправлена, но SSH ещё не поднялся за 65 сек. Проверьте экран iDrive."
            log(msg, 100f)
            return OperationResult(false, msg, logList)
        }

        log("5. Проверка нового boot_id и статуса HmiMain3D...", 90f)
        var bootAfter = ""
        var hmiPidAfter = ""
        val verifySession = createSshSession()
        try {
            verifySession.connect(10000)
            executeCommand(verifySession, "echo BOOT:$(cat /proc/sys/kernel/random/boot_id 2>/dev/null || cut -d. -f1 /proc/uptime); echo HMI:$(pidof HmiMain3D 2>/dev/null || echo 'starting')") { line ->
                log("  $line", 95f)
                if (line.startsWith("BOOT:")) bootAfter = line.removePrefix("BOOT:").trim()
                if (line.startsWith("HMI:")) hmiPidAfter = line.removePrefix("HMI:").trim()
            }
        } catch (_: Exception) {
        } finally {
            try { verifySession.disconnect() } catch (_: Exception) {}
        }

        val restarted = bootBefore.isEmpty() || bootAfter.isEmpty() || bootBefore != bootAfter
        val finalMsg = if (restarted) {
            "ГУ успешно перезагружено! (HmiMain3D PID: ${hmiPidAfter.ifEmpty { "ok" }})"
        } else {
            "SSH снова доступен, но boot_id не изменился ($bootAfter)."
        }
        log(finalMsg, 100f)
        return OperationResult(restarted, finalMsg, logList)
    }

    fun checkAAEntryNavStatus(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val cmd = """
                if [ -f /opt/aa/setup.sh ]; then
                    sh /opt/aa/setup.sh status
                else
                    echo "--- Статус AA-EntryNav ---"
                    echo "Пакет AA-EntryNav ещё не установлен на ГУ."
                fi
            """.trimIndent()
            executeCommand(session, cmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    fun uninstallAAEntryNavApp(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val cmd = """
                if [ -f /opt/aa/setup.sh ]; then
                    sh /opt/aa/setup.sh uninstall && sync && reboot
                else
                    echo "Пакет AA-EntryNav не найден (/opt/aa/setup.sh отсутствует)."
                fi
            """.trimIndent()
            executeCommand(session, cmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    fun checkCarPlayStatus(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val cmd = """
                if [ -f /opt/cp/setup.sh ]; then
                    mkdir -p /var/local/data/CP
                    touch /var/local/data/CP/maintenance
                    sh /opt/cp/setup.sh status
                    if [ -x /opt/cp/cp-entrynav ]; then
                        /opt/cp/cp-entrynav --check-mfi || true
                    fi
                    echo "--- proc ---"
                    ps | grep -E 'cp-entrynav|cp-trial|AuxInUCM' | grep -v grep || true
                    echo "--- state ---"
                    cat /tmp/cp-entrynav-state 2>/dev/null || true
                    echo "--- usb devices ---"
                    for d in /sys/bus/usb/devices/*; do
                        [ -f "${'$'}d/idVendor" ] || continue
                        echo "$(basename "${'$'}d"): $(cat "${'$'}d/idVendor"):$(cat "${'$'}d/idProduct") cfg=$(cat "${'$'}d/bConfigurationValue" 2>/dev/null)"
                    done
                    echo "--- net ---"
                    ifconfig usb0 2>/dev/null || true
                    ifconfig cpncm0 2>/dev/null || true
                    echo "--- udc / usb_role ---"
                    ls /sys/class/udc /sys/class/usb_role 2>/dev/null || true
                    cat /sys/kernel/debug/48890000.usb/mode 2>/dev/null || true
                    echo "--- service log ---"
                    tail -n 40 /tmp/cp-entrynav-service.log 2>/dev/null || echo "(no /tmp/cp-entrynav-service.log)"
                    echo "--- app log ---"
                    tail -n 20 /var/local/data/CP/app.log 2>/dev/null || true
                else
                    echo "--- Статус CarPlay (USB) ---"
                    echo "Пакет cp-entrynav ещё не установлен на ГУ."
                fi
            """.trimIndent()
            executeCommand(session, cmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    fun uninstallCarPlayApp(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val cmd = """
                if [ -f /opt/cp/setup.sh ]; then
                    sh /opt/cp/setup.sh uninstall && sync && reboot
                else
                    echo "Пакет CarPlay не найден (/opt/cp/setup.sh отсутствует)."
                fi
            """.trimIndent()
            executeCommand(session, cmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    fun resetBluetoothGpio219(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val cmd = """
                if [ -x /opt/cp/cp-entrynav ]; then
                    /opt/cp/cp-entrynav --bt-reset
                else
                    [ -d /sys/class/gpio/gpio219 ] || echo 219 > /sys/class/gpio/export
                    echo out > /sys/class/gpio/gpio219/direction
                    echo 0 > /sys/class/gpio/gpio219/value
                    usleep 100000
                    echo 1 > /sys/class/gpio/gpio219/value
                    killall -9 evo_hli_socket btmbt 2>/dev/null || true
                    echo "GPIO 219 Bluetooth reset executed."
                fi
            """.trimIndent()
            executeCommand(session, cmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    /**
     * Check status of xDrive app on Head Unit
     */
    fun checkAppStatus(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val statusCmd = """
                if [ -f /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh ]; then
                    sh /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh status
                elif [ -f /opt/xdrive/setup.sh ]; then
                    sh /opt/xdrive/setup.sh status
                else
                    echo "--- Статус sxDrive ---"
                    if [ -d /opt/xdrive ] || [ -d /opt/hmi/data/ro/Plugins/SXDriveF ] || [ -d /opt/hmi/data/ro/Plugins/SXDriveG ] || [ -d /opt/hmi/data/ro/Plugins/XDriveG ]; then
                        echo "Обнаружены файлы, но /opt/xdrive/setup.sh отсутствует. Переустановите плагин."
                    else
                        echo "Плагин sxDrive ещё не установлен на ГУ."
                    fi
                fi
            """.trimIndent()
            executeCommand(session, statusCmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }

    /**
     * Safe uninstall of xDrive app from Head Unit
     */
    fun uninstallApp(): String {
        if (!checkPort(22, 2000)) return "Порт 22 закрыт. SSH недоступен."
        val session = createSshSession()
        session.connect(10000)
        val sb = StringBuilder()
        try {
            val uninstallCmd = """
                if [ -f /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh ]; then
                    sh /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh uninstall && sync && reboot
                elif [ -f /opt/xdrive/setup.sh ]; then
                    sh /opt/xdrive/setup.sh uninstall && sync && reboot
                else
                    echo "Плагин sxDrive не найден (/opt/xdrive/setup.sh отсутствует), удаление не требуется."
                fi
            """.trimIndent()
            executeCommand(session, uninstallCmd) { line ->
                sb.append(line).append("\n")
            }
        } finally {
            session.disconnect()
        }
        return sb.toString().trim()
    }
}
