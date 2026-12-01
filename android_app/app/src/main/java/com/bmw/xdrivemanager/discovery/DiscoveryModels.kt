package com.bmw.xdrivemanager.discovery

import android.net.Network
import java.net.InetAddress

/**
 * Represents the current status of head unit network discovery.
 */
sealed class DiscoveryState {
    object Idle : DiscoveryState()

    data class Searching(
        val message: String,
        val adapterWithoutAddress: Boolean = false
    ) : DiscoveryState()

    data class Discovered(
        val headUnit: DiscoveredHeadUnit
    ) : DiscoveryState()

    data class Error(
        val message: String
    ) : DiscoveryState()
}

/**
 * Details of a discovered BMW head unit.
 */
data class DiscoveredHeadUnit(
    val ip: String,
    val port22Open: Boolean,
    val port6801Open: Boolean,
    val sshBanner: String? = null,
    val interfaceName: String? = null,
    val network: Network? = null,
    val localAddress: InetAddress? = null
) {
    val isSshReady: Boolean get() = port22Open
    val isDiagReady: Boolean get() = port6801Open
}

/**
 * A target candidate evaluated during discovery.
 */
data class HeadUnitCandidate(
    val ip: String,
    val source: String,
    val tier: Int = 0
)

/**
 * Network link classification matching Flare Drive reverse-engineering findings.
 */
enum class LinkKind {
    Tethered,
    Ethernet,
    CarWifi,
    OtherWifi
}

/**
 * Represents an active network interface or Android Network link.
 */
data class CarLink(
    val interfaceName: String,
    val address: InetAddress,
    val prefixLength: Int,
    val network: Network?,
    val kind: LinkKind,
    val gatewayAddresses: List<String> = emptyList()
) {
    val isLinkLocal: Boolean
        get() = address.isLinkLocalAddress || address.hostAddress?.startsWith("169.254.") == true
}
