package com.bmw.xdrivemanager.discovery

import android.content.Context
import android.net.ConnectivityManager
import android.net.LinkAddress
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.os.Build
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.Socket
import java.nio.charset.StandardCharsets
import java.util.Collections
import java.util.concurrent.ConcurrentHashMap

/**
 * Head Unit Auto-Discovery engine reverse-engineered from Flare Drive (classes wq1, bv, cw0, mw0).
 *
 * Implements:
 * 1. Dual-path link discovery: ConnectivityManager NetworkCallback with stripped internet capabilities
 *    combined with fallback POSIX NetworkInterface survey (eth\d+) to detect Ethernet Tethering.
 * 2. Prioritized candidate probing:
 *    - Tier 0: Configured IP + Well-known BMW link-local addresses (169.254.1.0, 169.254.199.99, 169.254.199.119) + gateways.
 *    - Tier 1: Ethernet / Tethered subnet sweep guarded by totalHosts <= 2048 safety gate.
 *    - Tier 2: Car Wi-Fi subnet sweep guarded by totalHosts <= 2048 safety gate.
 * 3. Zero cellular leakage: Probing sockets bound strictly to network interfaces (Network.bindSocket / SocketFactory).
 * 4. OpenSSH banner verification (port 22) and BMW ENET Diagnostic Gateway verification (port 6801).
 */
class HeadUnitDiscoveryManager(private val context: Context) {

    companion object {
        private const val TAG = "HeadUnitDiscovery"

        // Well-known BMW ENET Static IPs (from Flare Drive Luq1 and AA-EntryNav)
        val WELL_KNOWN_BMW_IPS = listOf(
            "169.254.1.0",      // Default EntryNav2 / NBT Evo static ENET IP
            "169.254.199.99",    // BMW Central Gateway / DoIP Diagnostic IP
            "169.254.199.119"    // BMW Programming Gateway IP
        )

        const val PORT_SSH = 22
        const val PORT_ENET_DIAG = 6801

        private const val TIMEOUT_TIER0_MS = 1500
        private const val TIMEOUT_SWEEP_MS = 400
        private const val TIMEOUT_SO_MS = 1500
        private const val MAX_CONCURRENT_PROBES = 64
        private const val MAX_SUBARRAY_HOSTS = 2048

        private val POSIX_ETHERNET_REGEX = Regex("^(eth|usb|rndis)\\d+$", RegexOption.IGNORE_CASE)
    }

    private val connectivityManager: ConnectivityManager =
        context.applicationContext.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager

    private val activeNetworks = ConcurrentHashMap<Network, LinkProperties>()
    private var activeCallback: ConnectivityManager.NetworkCallback? = null
    private var discoveryJob: Job? = null
    private var currentStateListener: ((DiscoveryState) -> Unit)? = null
    private var lastConfiguredIp: String? = null
    private val managerScope = CoroutineScope(Dispatchers.IO + SupervisorJob())

    /**
     * Starts continuous auto-discovery as a cold Flow.
     * Emits state changes as interfaces connect/disconnect or when a head unit is discovered.
     */
    fun startDiscovery(configuredIp: String? = null): Flow<DiscoveryState> = callbackFlow {
        Log.i(TAG, "Starting Head Unit auto-discovery...")
        lastConfiguredIp = configuredIp
        val currentListener: (DiscoveryState) -> Unit = { state -> trySend(state) }
        currentStateListener = currentListener
        trySend(DiscoveryState.Searching("Инициализация сетевого мониторинга..."))

        val networkCallback = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) {
                Log.d(TAG, "Network available: $network")
                val lp = connectivityManager.getLinkProperties(network)
                if (lp != null) {
                    activeNetworks[network] = lp
                }
                triggerScan("Сеть подключена: $network")
            }

            override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) {
                Log.d(TAG, "LinkProperties changed for network $network: ${linkProperties.interfaceName}")
                activeNetworks[network] = linkProperties
                triggerScan("Параметры сети обновлены: ${linkProperties.interfaceName}")
            }

            override fun onLost(network: Network) {
                Log.d(TAG, "Network lost: $network")
                activeNetworks.remove(network)
                triggerScan("Сеть отключена")
            }
        }

        activeCallback = networkCallback

        // Register capability-stripped request to capture non-internet link-local & car networks
        val request = NetworkRequest.Builder()
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_NOT_RESTRICTED)
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_TRUSTED)
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
            .build()

        try {
            connectivityManager.registerNetworkCallback(request, networkCallback)
        } catch (e: Exception) {
            Log.e(TAG, "Failed to register network callback", e)
            trySend(DiscoveryState.Error("Ошибка регистрации сетевого слушателя: ${e.message}"))
        }

        // Launch initial survey immediately
        val currentJob = launchScan(
            configuredIp = configuredIp,
            onState = currentListener
        )
        discoveryJob?.cancel()
        discoveryJob = currentJob

        awaitClose {
            Log.i(TAG, "Stopping Head Unit auto-discovery...")
            if (discoveryJob === currentJob) {
                discoveryJob?.cancel()
                discoveryJob = null
            }
            if (currentStateListener === currentListener) {
                currentStateListener = null
            }
            try {
                connectivityManager.unregisterNetworkCallback(networkCallback)
            } catch (e: Exception) {
                Log.w(TAG, "Exception while unregistering network callback: ${e.message}")
            }
            if (activeCallback === networkCallback) {
                activeNetworks.clear()
                activeCallback = null
            }
        }
    }.flowOn(Dispatchers.IO)

    /**
     * Triggers an immediate rescan on the active discovery job.
     */
    private fun triggerScan(reason: String) {
        Log.d(TAG, "Triggering scan: $reason")
        val listener = currentStateListener ?: return
        discoveryJob?.cancel()
        discoveryJob = launchScan(
            configuredIp = lastConfiguredIp,
            onState = listener
        )
    }

    /**
     * Stops the discovery process and cancels ongoing background jobs.
     */
    fun stopDiscovery() {
        discoveryJob?.cancel()
        discoveryJob = null
        currentStateListener = null
        activeCallback?.let { cb ->
            try {
                connectivityManager.unregisterNetworkCallback(cb)
            } catch (e: Exception) {
                Log.w(TAG, "Error unregistering callback during stop: ${e.message}")
            }
            activeCallback = null
        }
        activeNetworks.clear()
    }

    /**
     * Executes a single full survey and probe pass across all tiers.
     */
    private fun launchScan(
        configuredIp: String?,
        onState: (DiscoveryState) -> Unit
    ): Job = managerScope.launch(Dispatchers.IO) {
        try {
            while (isActive) {
                val surveyResult = performLinkSurvey()

                if (surveyResult.adapterWithoutAddress) {
                    onState(
                        DiscoveryState.Searching(
                            message = "Обнаружен USB-Ethernet адаптер, но IP не назначен.\nВключите 'Ethernet-модем' в настройках телефона.",
                            adapterWithoutAddress = true
                        )
                    )
                }

                if (surveyResult.links.isEmpty() && !surveyResult.adapterWithoutAddress) {
                    onState(
                        DiscoveryState.Searching(
                            message = "Ожидание подключения: подключите ENET кабель к OBD-II или подключитесь к Wi-Fi ГУ..."
                        )
                    )
                } else if (surveyResult.links.isNotEmpty()) {
                    val linkDesc = surveyResult.links.joinToString(", ") { "${it.interfaceName} (${it.address.hostAddress}/${it.prefixLength})" }
                    Log.i(TAG, "Active links found: $linkDesc")

                    val candidates = compileCandidates(configuredIp, surveyResult.links)
                    if (candidates.isEmpty()) {
                        onState(DiscoveryState.Searching("Активные интерфейсы найдены ($linkDesc), генерация адресов..."))
                    } else {
                        onState(DiscoveryState.Searching("Опрос ГУ: проверка ${candidates.size} адресов на $linkDesc..."))

                        // Tier 0 Fast-Path Probing
                        val tier0Candidates = candidates.filter { it.tier == 0 }
                        Log.d(TAG, "Probing Tier 0 (${tier0Candidates.size} candidates)...")
                        val discoveredTier0 = probeCandidateBatch(tier0Candidates, surveyResult.links, TIMEOUT_TIER0_MS)

                        if (discoveredTier0 != null) {
                            Log.i(TAG, "Head unit found in Tier 0: ${discoveredTier0.ip}")
                            onState(DiscoveryState.Discovered(discoveredTier0))
                            return@launch // Head unit found! Keep state until disconnect or user rescan
                        }

                        // Tier 1 (Ethernet Subnet) and Tier 2 (Car Wi-Fi Subnet) Sweeps
                        val sweepCandidates = candidates.filter { it.tier > 0 }
                        if (sweepCandidates.isNotEmpty() && isActive) {
                            onState(DiscoveryState.Searching("Быстрый опрос подсети (${sweepCandidates.size} адресов)..."))
                            Log.d(TAG, "Probing sweep candidates (${sweepCandidates.size} candidates)...")
                            val discoveredSweep = probeCandidateBatch(sweepCandidates, surveyResult.links, TIMEOUT_SWEEP_MS)

                            if (discoveredSweep != null) {
                                Log.i(TAG, "Head unit found in subnet sweep: ${discoveredSweep.ip}")
                                onState(DiscoveryState.Discovered(discoveredSweep))
                                return@launch
                            }
                        }

                        onState(DiscoveryState.Searching("ГУ не ответило на адреса $linkDesc. Ожидание повтора..."))
                    }
                }

                // Wait before next polling pass (e.g. 5 seconds)
                delay(5000L)
            }
        } catch (e: CancellationException) {
            Log.d(TAG, "Discovery scan cancelled")
        } catch (e: Exception) {
            Log.e(TAG, "Exception during discovery scan", e)
            onState(DiscoveryState.Error("Ошибка при сканировании: ${e.message}"))
        }
    }

    /**
     * Link Survey representation.
     */
    data class LinkSurveyResult(
        val links: List<CarLink>,
        val adapterWithoutAddress: Boolean
    )

    /**
     * Surveys active network interfaces using both ConnectivityManager and POSIX fallback.
     */
    fun performLinkSurvey(): LinkSurveyResult {
        val discoveredLinks = mutableListOf<CarLink>()
        var adapterWithoutAddress = false

        // 1. ConnectivityManager links
        val seenAddresses = mutableSetOf<String>()

        // Check tracked networks + active network
        val allNetworks = activeNetworks.keys.toMutableSet()
        connectivityManager.activeNetwork?.let { allNetworks.add(it) }

        for (network in allNetworks) {
            val caps = connectivityManager.getNetworkCapabilities(network) ?: continue
            val lp = connectivityManager.getLinkProperties(network) ?: continue

            val kind = when {
                caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> LinkKind.Ethernet
                caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> {
                    if (caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)) {
                        LinkKind.OtherWifi
                    } else {
                        LinkKind.CarWifi
                    }
                }
                else -> null
            }

            if (kind != null) {
                val gateways = mutableListOf<String>()
                for (route in lp.routes) {
                    val gw = route.gateway
                    if (gw is Inet4Address && !gw.isAnyLocalAddress && !gw.isLoopbackAddress) {
                        gw.hostAddress?.let { gateways.add(it) }
                    }
                }

                for (linkAddr in lp.linkAddresses) {
                    val addr = linkAddr.address
                    if (addr is Inet4Address && !addr.isLoopbackAddress) {
                        val host = addr.hostAddress ?: continue
                        seenAddresses.add(host)
                        discoveredLinks.add(
                            CarLink(
                                interfaceName = lp.interfaceName ?: "unknown",
                                address = addr,
                                prefixLength = linkAddr.prefixLength,
                                network = network,
                                kind = kind,
                                gatewayAddresses = gateways
                            )
                        )
                    }
                }
            }
        }

        // 2. POSIX fallback check (detects USB-Ethernet adapters plugged in, with or without tethering)
        try {
            val interfaces = Collections.list(NetworkInterface.getNetworkInterfaces())
            for (intf in interfaces) {
                val name = intf.name ?: ""
                if (POSIX_ETHERNET_REGEX.matches(name)) {
                    val isUp = try { intf.isUp } catch (_: Exception) { false }
                    if (!isUp) continue

                    val inetAddresses = Collections.list(intf.inetAddresses)
                    val ipv4Addresses = inetAddresses.filterIsInstance<Inet4Address>().filter { !it.isLoopbackAddress }

                    if (ipv4Addresses.isEmpty()) {
                        adapterWithoutAddress = true
                        Log.d(TAG, "POSIX interface $name is UP but has no IPv4 address (tethering off)")
                    } else {
                        for (addr in ipv4Addresses) {
                            val host = addr.hostAddress ?: continue
                            if (!seenAddresses.contains(host)) {
                                // Default prefix 16 for link-local, 24 for standard LAN
                                val prefix = if (host.startsWith("169.254.")) 16 else 24
                                discoveredLinks.add(
                                    CarLink(
                                        interfaceName = name,
                                        address = addr,
                                        prefixLength = prefix,
                                        network = null,
                                        kind = LinkKind.Tethered,
                                        gatewayAddresses = emptyList()
                                    )
                                )
                                seenAddresses.add(host)
                            }
                        }
                    }
                }
            }
        } catch (e: Exception) {
            Log.w(TAG, "Failed to inspect POSIX network interfaces", e)
        }

        return LinkSurveyResult(discoveredLinks, adapterWithoutAddress)
    }

    /**
     * Compiles candidate IPs across Tier 0, Tier 1, and Tier 2.
     */
    fun compileCandidates(configuredIp: String?, links: List<CarLink>): List<HeadUnitCandidate> {
        return DiscoveryCandidateEngine.compileCandidates(configuredIp, links)
    }

    /**
     * Probes a batch of candidates concurrently with bounded semaphore parallelism.
     * Returns the first valid discovered HeadUnit, or null if none responded.
     */
    private suspend fun probeCandidateBatch(
        candidates: List<HeadUnitCandidate>,
        links: List<CarLink>,
        timeoutMs: Int
    ): DiscoveredHeadUnit? = withContext(Dispatchers.IO) {
        val semaphore = Semaphore(MAX_CONCURRENT_PROBES)

        val deferredResults = candidates.map { candidate ->
            async {
                semaphore.withPermit {
                    if (!isActive) return@withPermit null

                    // Find corresponding network link for socket binding
                    val matchingLink = findMatchingLink(candidate.ip, links)
                    val result = probeHost(candidate.ip, matchingLink, timeoutMs) ?: return@withPermit null

                    // Ignore generic LAN/Wi-Fi hosts that only expose SSH without ENET port 6801
                    val isAcceptable = if (candidate.tier > 0) {
                        result.port6801Open
                    } else {
                        result.port6801Open || (result.port22Open && (candidate.ip.startsWith("169.254.") || candidate.source == "Configured"))
                    }
                    if (isAcceptable) Pair(candidate, result) else null
                }
            }
        }

        // Wait for results, prioritizing any host with ENET port 6801 open
        var sshOnlyFallback: DiscoveredHeadUnit? = null
        for (deferred in deferredResults) {
            val match = deferred.await() ?: continue
            val res = match.second
            if (res.port6801Open) {
                deferredResults.forEach { it.cancel() }
                return@withContext res
            }
            if (sshOnlyFallback == null && res.port22Open) {
                sshOnlyFallback = res
            }
        }

        sshOnlyFallback
    }

    /**
     * Probes an individual host IP for Port 22 (SSH banner) and Port 6801 (BMW ENET Diagnostic).
     * Binds strictly to the candidate's network to avoid cellular leakage.
     */
    suspend fun probeHost(
        ip: String,
        link: CarLink?,
        connectTimeoutMs: Int
    ): DiscoveredHeadUnit? = withContext(Dispatchers.IO) {
        // Run SSH and Port 6801 probes concurrently
        val sshDeferred = async { probeSshPort(ip, link, connectTimeoutMs) }
        val diagDeferred = async { probeEnetDiagPort(ip, link, 800) }

        val sshResult = sshDeferred.await()
        val isDiagOpen = diagDeferred.await()

        val isSshOpen = sshResult.first
        val sshBanner = sshResult.second

        if (isSshOpen || isDiagOpen) {
            DiscoveredHeadUnit(
                ip = ip,
                port22Open = isSshOpen,
                port6801Open = isDiagOpen,
                sshBanner = sshBanner,
                interfaceName = link?.interfaceName,
                network = link?.network,
                localAddress = link?.address
            )
        } else {
            null
        }
    }

    /**
     * Probes Port 22 and checks for OpenSSH banner.
     */
    private fun probeSshPort(ip: String, link: CarLink?, timeoutMs: Int): Pair<Boolean, String?> {
        val socket = createBoundSocket(link)
        return try {
            socket.soTimeout = TIMEOUT_SO_MS
            socket.connect(InetSocketAddress(ip, PORT_SSH), timeoutMs)

            val reader = BufferedReader(InputStreamReader(socket.getInputStream(), StandardCharsets.UTF_8), 1024)
            val banner = reader.readLine()
            if (banner != null && banner.startsWith("SSH-")) {
                Log.d(TAG, "SSH banner verified on $ip:22 -> $banner")
                Pair(true, banner)
            } else {
                Pair(false, banner)
            }
        } catch (e: Exception) {
            Pair(false, null)
        } finally {
            try { socket.close() } catch (_: Exception) {}
        }
    }

    /**
     * Probes Port 6801 (BMW ENET Diagnostic Gateway / UDS DoIP).
     */
    private fun probeEnetDiagPort(ip: String, link: CarLink?, timeoutMs: Int): Boolean {
        val socket = createBoundSocket(link)
        return try {
            socket.connect(InetSocketAddress(ip, PORT_ENET_DIAG), timeoutMs)
            Log.d(TAG, "Port 6801 (BMW ENET Diag) connection succeeded on $ip")
            true
        } catch (e: Exception) {
            false
        } finally {
            try { socket.close() } catch (_: Exception) {}
        }
    }

    /**
     * Creates a socket bound to the network interface to prevent cellular data leakage.
     */
    private fun createBoundSocket(link: CarLink?): Socket {
        val net = link?.network
        if (net != null) {
            return try {
                net.socketFactory.createSocket()
            } catch (e: Exception) {
                Socket().also { s ->
                    try { net.bindSocket(s) } catch (_: Exception) {}
                }
            }
        }

        val socket = Socket()
        // If POSIX link has local address, bind locally
        if (link?.address != null && !socket.isBound) {
            try {
                socket.bind(InetSocketAddress(link.address, 0))
            } catch (_: Exception) {}
        }
        return socket
    }

    /**
     * Finds the most relevant CarLink for a candidate IP address.
     */
    private fun findMatchingLink(candidateIp: String, links: List<CarLink>): CarLink? {
        if (links.isEmpty()) return null

        // If candidate matches a link subnet, pick that link
        for (link in links) {
            val addr = link.address
            if (addr is Inet4Address && DiscoveryCandidateEngine.isIpInSubnet(candidateIp, addr, link.prefixLength)) {
                return link
            }
        }

        // If link-local IP, prefer Ethernet or Tethered link-local interface
        if (candidateIp.startsWith("169.254.")) {
            links.firstOrNull { it.isLinkLocal }?.let { return it }
            links.firstOrNull { it.kind == LinkKind.Ethernet || it.kind == LinkKind.Tethered }?.let { return it }
        }

        // Fallback to first available link
        return links.firstOrNull()
    }
}
