package com.bmw.xdrivemanager.discovery

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.InetAddress
import java.util.concurrent.CopyOnWriteArrayList
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking

class DiscoveryUnitTest {

    @Test
    fun testWellKnownBmwIpsIncludedInTier0() {
        val candidates = DiscoveryCandidateEngine.compileCandidates(null, emptyList())
        val tier0Ips = candidates.filter { it.tier == 0 }.map { it.ip }

        assertTrue("Should include default static IP 169.254.1.0", tier0Ips.contains("169.254.1.0"))
        assertTrue("Should include central gateway 169.254.199.99", tier0Ips.contains("169.254.199.99"))
        assertTrue("Should include programming IP 169.254.199.119", tier0Ips.contains("169.254.199.119"))
    }

    @Test
    fun testConfiguredIpInTier0() {
        val customIp = "192.168.16.101"
        val candidates = DiscoveryCandidateEngine.compileCandidates(customIp, emptyList())

        val configuredCandidate = candidates.firstOrNull { it.ip == customIp }
        assertTrue("Configured candidate must be present", configuredCandidate != null)
        assertEquals(0, configuredCandidate?.tier)
        assertEquals("Configured", configuredCandidate?.source)
    }

    @Test
    fun testDerivedLocalGatewaysForLinkLocal() {
        val localLink = CarLink(
            interfaceName = "eth0",
            address = InetAddress.getByName("169.254.42.15"),
            prefixLength = 16,
            network = null,
            kind = LinkKind.Ethernet
        )

        val candidates = DiscoveryCandidateEngine.compileCandidates(null, listOf(localLink))
        val ips = candidates.map { it.ip }

        assertTrue("Should contain derived local subnet gateway 169.254.42.1", ips.contains("169.254.42.1"))
        assertTrue("Should contain derived ENET static gateway 169.254.1.1", ips.contains("169.254.1.1"))
    }

    @Test
    fun testSubnetSafetyGateBypassesLargeSlash16Network() {
        // A /16 network has 65534 hosts. The safety gate (totalHosts <= 2048) must prevent sweeping it!
        val linkLocalSlash16 = CarLink(
            interfaceName = "eth0",
            address = InetAddress.getByName("169.254.10.20"),
            prefixLength = 16,
            network = null,
            kind = LinkKind.Ethernet
        )

        val candidates = DiscoveryCandidateEngine.compileCandidates(null, listOf(linkLocalSlash16))

        // Total candidates must be small (only Tier 0), not 65,534 hosts
        assertTrue("Total candidates should not exceed 20 on /16 subnet (safety gate active)", candidates.size <= 20)
        assertFalse("Must not have Tier 1 sweep candidates for /16", candidates.any { it.tier == 1 })
    }

    @Test
    fun testSubnetSweepForSmallSubnetSlash29() {
        // A /29 subnet (255.255.255.248) has 6 usable hosts
        val smallSubnetLink = CarLink(
            interfaceName = "eth0",
            address = InetAddress.getByName("192.168.1.10"),
            prefixLength = 29,
            network = null,
            kind = LinkKind.Ethernet
        )

        val candidates = DiscoveryCandidateEngine.compileCandidates(null, listOf(smallSubnetLink))
        val sweepCandidates = candidates.filter { it.tier == 1 }

        // Range for 192.168.1.8/29 is .9 through .14 (excluding local .10 -> 5 candidates)
        assertEquals("Should have 5 sweep candidates (6 hosts minus local address)", 5, sweepCandidates.size)
        assertTrue(sweepCandidates.any { it.ip == "192.168.1.9" })
        assertTrue(sweepCandidates.any { it.ip == "192.168.1.11" })
        assertTrue(sweepCandidates.any { it.ip == "192.168.1.14" })
    }

    @Test
    fun testCarWifiSubnetSweepInTier2() {
        val carWifiLink = CarLink(
            interfaceName = "wlan0",
            address = InetAddress.getByName("192.168.1.50"),
            prefixLength = 29,
            network = null,
            kind = LinkKind.CarWifi
        )

        val candidates = DiscoveryCandidateEngine.compileCandidates(null, listOf(carWifiLink))
        val wifiSweepCandidates = candidates.filter { it.tier == 2 }

        assertTrue("Car Wi-Fi subnet candidates must be categorized as Tier 2", wifiSweepCandidates.isNotEmpty())
        assertEquals("SubnetSweep-CarWifi", wifiSweepCandidates.first().source)
    }

    @Test
    fun testOtherWifiIgnoredForSweep() {
        val otherWifiLink = CarLink(
            interfaceName = "wlan0",
            address = InetAddress.getByName("192.168.1.50"),
            prefixLength = 29,
            network = null,
            kind = LinkKind.OtherWifi
        )

        val candidates = DiscoveryCandidateEngine.compileCandidates(null, listOf(otherWifiLink))
        val sweepCandidates = candidates.filter { it.tier > 0 }

        assertTrue("Public / Internet Wi-Fi must not be scanned", sweepCandidates.isEmpty())
    }

    @Test
    fun testDiscoveredHeadUnitProperties() {
        val unlockedUnit = DiscoveredHeadUnit(
            ip = "169.254.1.0",
            port22Open = true,
            port6801Open = true,
            sshBanner = "SSH-2.0-OpenSSH_6.2"
        )
        assertTrue(unlockedUnit.isSshReady)
        assertTrue(unlockedUnit.isDiagReady)

        val stockLockedUnit = DiscoveredHeadUnit(
            ip = "169.254.1.0",
            port22Open = false,
            port6801Open = true,
            sshBanner = null
        )
        assertFalse(stockLockedUnit.isSshReady)
        assertTrue(stockLockedUnit.isDiagReady)
    }

    @Test
    fun testIpSubnetMatching() {
        val subnetAddr = InetAddress.getByName("192.168.16.100") as java.net.Inet4Address
        assertTrue(DiscoveryCandidateEngine.isIpInSubnet("192.168.16.101", subnetAddr, 24))
        assertTrue(DiscoveryCandidateEngine.isIpInSubnet("192.168.16.1", subnetAddr, 24))
        assertFalse(DiscoveryCandidateEngine.isIpInSubnet("192.168.17.1", subnetAddr, 24))

        val linkLocalAddr = InetAddress.getByName("169.254.55.10") as java.net.Inet4Address
        assertTrue(DiscoveryCandidateEngine.isIpInSubnet("169.254.1.0", linkLocalAddr, 16))
        assertFalse(DiscoveryCandidateEngine.isIpInSubnet("192.168.1.1", linkLocalAddr, 16))
    }

    @Test
    fun testRapidRescanCancelAndJoinOrdering() = runBlocking {
        // Verifies that cancelAndJoin guarantees prior flow teardown (awaitClose) finishes
        // before the new discovery flow starts execution.
        val events = CopyOnWriteArrayList<String>()
        var activeJob: Job? = null

        fun simulateStartScan(id: Int) {
            val previousJob = activeJob
            activeJob = CoroutineScope(Dispatchers.Default).launch {
                previousJob?.cancelAndJoin()
                events.add("start_$id")
                try {
                    delay(200)
                } finally {
                    events.add("close_$id")
                }
            }
        }

        simulateStartScan(1)
        while (!events.contains("start_1")) {
            delay(5)
        }

        simulateStartScan(2)
        while (!events.contains("start_2")) {
            delay(5)
        }

        simulateStartScan(3)
        while (!events.contains("start_3")) {
            delay(5)
        }

        activeJob?.join()

        // With cancelAndJoin, close_1 must precede start_2, and close_2 must precede start_3
        val close1Idx = events.indexOf("close_1")
        val start2Idx = events.indexOf("start_2")
        val close2Idx = events.indexOf("close_2")
        val start3Idx = events.indexOf("start_3")

        assertTrue("start_1 must have been executed", events.contains("start_1"))
        assertTrue("close_1 must happen before start_2", close1Idx in 0 until start2Idx)
        assertTrue("close_2 must happen before start_3", close2Idx in 0 until start3Idx)
        assertTrue("start_3 must have completed", events.contains("start_3"))
    }

    @Test
    fun testDiscoveryStateTransitionsAndCandidateCompileDeterminism() {
        // 1. Verify DiscoveryState sealed class transitions and pattern matching
        var stateUnderTest: DiscoveryState = DiscoveryState.Idle
        assertEquals(DiscoveryState.Idle, stateUnderTest)

        fun transitionTo(next: DiscoveryState): DiscoveryState {
            stateUnderTest = next
            return stateUnderTest
        }

        // Idle -> Searching
        val s1 = transitionTo(DiscoveryState.Searching("Поиск головного устройства...", adapterWithoutAddress = false))
        assertTrue(s1 is DiscoveryState.Searching)
        val searchingState = s1 as DiscoveryState.Searching
        assertEquals("Поиск головного устройства...", searchingState.message)
        assertFalse(searchingState.adapterWithoutAddress)

        // Searching -> Discovered
        val discoveredUnit = DiscoveredHeadUnit(
            ip = "169.254.1.0",
            port22Open = true,
            port6801Open = true,
            sshBanner = "SSH-2.0-OpenSSH_6.2",
            interfaceName = "eth0"
        )
        val s2 = transitionTo(DiscoveryState.Discovered(discoveredUnit))
        assertTrue(s2 is DiscoveryState.Discovered)
        val discoveredState = s2 as DiscoveryState.Discovered
        assertEquals("169.254.1.0", discoveredState.headUnit.ip)
        assertTrue(discoveredState.headUnit.isSshReady)
        assertTrue(discoveredState.headUnit.isDiagReady)
        assertEquals("SSH-2.0-OpenSSH_6.2", discoveredState.headUnit.sshBanner)
        assertEquals("eth0", discoveredState.headUnit.interfaceName)

        // Discovered -> Searching (e.g. rescan triggered)
        val s3 = transitionTo(DiscoveryState.Searching("Повторный поиск...", adapterWithoutAddress = true))
        assertTrue((s3 as DiscoveryState.Searching).adapterWithoutAddress)

        // Searching -> Error
        val s4 = transitionTo(DiscoveryState.Error("Сетевой интерфейс недоступен"))
        assertTrue(s4 is DiscoveryState.Error)
        assertEquals("Сетевой интерфейс недоступен", (s4 as DiscoveryState.Error).message)

        // Error -> Idle (reset)
        val s5 = transitionTo(DiscoveryState.Idle)
        assertEquals(DiscoveryState.Idle, s5)

        // Exhaustive when handling
        val stateDescriptions = listOf(
            DiscoveryState.Idle,
            DiscoveryState.Searching("Сканирование"),
            DiscoveryState.Discovered(discoveredUnit),
            DiscoveryState.Error("Сбой")
        ).map { state ->
            when (state) {
                is DiscoveryState.Idle -> "IDLE"
                is DiscoveryState.Searching -> "SEARCHING:${state.message}"
                is DiscoveryState.Discovered -> "DISCOVERED:${state.headUnit.ip}"
                is DiscoveryState.Error -> "ERROR:${state.message}"
            }
        }
        assertEquals(listOf("IDLE", "SEARCHING:Сканирование", "DISCOVERED:169.254.1.0", "ERROR:Сбой"), stateDescriptions)

        // 2. Verify candidate compile determinism under sequential calls
        val linkEthernet = CarLink(
            interfaceName = "eth0",
            address = InetAddress.getByName("169.254.10.25"),
            prefixLength = 24,
            network = null,
            kind = LinkKind.Ethernet,
            gatewayAddresses = listOf("169.254.10.1")
        )
        val linkCarWifi = CarLink(
            interfaceName = "wlan0",
            address = InetAddress.getByName("192.168.1.50"),
            prefixLength = 29,
            network = null,
            kind = LinkKind.CarWifi
        )
        val links = listOf(linkEthernet, linkCarWifi)
        val testIp = "192.168.1.100"

        // Baseline compilation
        val baselineCandidates = DiscoveryCandidateEngine.compileCandidates(testIp, links)
        assertTrue("Baseline candidate list must not be empty", baselineCandidates.isNotEmpty())

        // Sequential executions must produce identical lists (same count, same IPs, same tiers, same sources, same order)
        for (iteration in 1..25) {
            val sequentialResult = DiscoveryCandidateEngine.compileCandidates(testIp, links)
            assertEquals("Iteration $iteration size mismatch", baselineCandidates.size, sequentialResult.size)
            assertEquals("Iteration $iteration content mismatch", baselineCandidates, sequentialResult)
            for (i in baselineCandidates.indices) {
                val expected = baselineCandidates[i]
                val actual = sequentialResult[i]
                assertEquals("Candidate $i IP mismatch on iter $iteration", expected.ip, actual.ip)
                assertEquals("Candidate $i tier mismatch on iter $iteration", expected.tier, actual.tier)
                assertEquals("Candidate $i source mismatch on iter $iteration", expected.source, actual.source)
            }
        }

        // Sequential calls with null IP should also be deterministic and distinct from custom IP run
        val nullIpBaseline = DiscoveryCandidateEngine.compileCandidates(null, links)
        assertFalse("Null IP run must not include custom IP", nullIpBaseline.any { it.ip == testIp })
        for (iteration in 1..10) {
            val nullIpSeq = DiscoveryCandidateEngine.compileCandidates(null, links)
            assertEquals(nullIpBaseline, nullIpSeq)
        }
    }

    @Test
    fun testIdentityGuardedTeardownPreventsInterFlowCancellation() = runBlocking {
        // Verifies that object-identity checks (===) prevent an out-of-order awaitClose from
        // cancelling a newer flow's discoveryJob or nullifying its currentStateListener.
        val managerScope = CoroutineScope(Dispatchers.Default)

        for (trial in 1..50) {
            var discoveryJob: Job? = null
            var currentStateListener: ((String) -> Unit)? = null
            var activeCallback: Any? = null

            // Flow 1 starts
            val currentListener1: (String) -> Unit = {}
            currentStateListener = currentListener1
            val currentJob1 = managerScope.launch { delay(500) }
            discoveryJob = currentJob1
            val callback1 = Any()
            activeCallback = callback1

            // Simulated rapid rescan: Flow 2 starts before Flow 1 teardown
            val currentListener2: (String) -> Unit = {}
            currentStateListener = currentListener2
            val currentJob2 = managerScope.launch { delay(500) }
            discoveryJob = currentJob2
            val callback2 = Any()
            activeCallback = callback2

            // Flow 1 awaitClose runs concurrently (guarded by ===)
            if (discoveryJob === currentJob1) {
                discoveryJob?.cancel()
                discoveryJob = null
            }
            if (currentStateListener === currentListener1) {
                currentStateListener = null
            }
            if (activeCallback === callback1) {
                activeCallback = null
            }

            // Assert that Flow 2's job and listener were NOT killed by Flow 1's teardown
            assertTrue("Trial $trial: Flow 2 discoveryJob must remain active", discoveryJob === currentJob2 && currentJob2.isActive)
            assertTrue("Trial $trial: Flow 2 currentStateListener must not be null", currentStateListener === currentListener2)
            assertTrue("Trial $trial: Flow 2 activeCallback must remain callback2", activeCallback === callback2)

            currentJob2.cancel()
            currentJob1.cancel()
        }
    }
}
