package com.bmw.xdrivemanager.discovery

import java.net.Inet4Address
import java.net.InetAddress

/**
 * Pure candidate compilation and subnet sweep engine reverse-engineered from Flare Drive.
 * Separated from Android Context for high-speed execution and 100% JVM testability.
 */
object DiscoveryCandidateEngine {

    val WELL_KNOWN_BMW_IPS = listOf(
        "169.254.1.0",      // Default EntryNav2 / NBT Evo static ENET IP
        "169.254.199.99",    // BMW Central Gateway / DoIP Diagnostic IP
        "169.254.199.119"    // BMW Programming Gateway IP
    )

    const val MAX_SUBARRAY_HOSTS = 2048

    /**
     * Compiles candidate IPs across Tier 0, Tier 1, and Tier 2.
     */
    fun compileCandidates(configuredIp: String?, links: List<CarLink>): List<HeadUnitCandidate> {
        val candidates = LinkedHashMap<String, HeadUnitCandidate>()

        fun addCandidate(ip: String, source: String, tier: Int) {
            if (isValidIpv4(ip) && !candidates.containsKey(ip)) {
                candidates[ip] = HeadUnitCandidate(ip, source, tier)
            }
        }

        // 1. Configured IP (Tier 0)
        if (!configuredIp.isNullOrBlank()) {
            addCandidate(configuredIp.trim(), "Configured", 0)
        }

        // 2. Well-known BMW link-local static IPs (Tier 0)
        for (wellKnown in WELL_KNOWN_BMW_IPS) {
            addCandidate(wellKnown, "Well-Known", 0)
        }

        // 3. Inspect gateways and subnets for each link
        for (link in links) {
            val localIpStr = link.address.hostAddress ?: continue

            // Add routes / gateways if present
            for (gw in link.gatewayAddresses) {
                addCandidate(gw, "RouteGateway", 0)
            }

            // If link is link-local, add common ENET host offsets (169.254.X.1, 169.254.1.1)
            if (link.isLinkLocal) {
                val parts = localIpStr.split(".")
                if (parts.size == 4) {
                    addCandidate("${parts[0]}.${parts[1]}.${parts[2]}.1", "DerivedLocalGateway", 0)
                    addCandidate("${parts[0]}.${parts[1]}.1.1", "DerivedEnetGateway", 0)
                }
            }

            // 4. Subnet Sweeps (Tier 1 for Ethernet/Tethered, Tier 2 for CarWi-Fi)
            if (link.kind != LinkKind.OtherWifi && link.prefixLength in 16..30) {
                val totalHosts = (1L shl (32 - link.prefixLength)) - 2
                if (totalHosts <= MAX_SUBARRAY_HOSTS) {
                    // Safety gate passed: sweep subnet
                    val tier = if (link.kind == LinkKind.CarWifi) 2 else 1
                    if (link.address is Inet4Address) {
                        val sweepIps = generateSubnetIps(link.address, link.prefixLength)
                        for (ip in sweepIps) {
                            addCandidate(ip, "SubnetSweep-${link.kind.name}", tier)
                        }
                    }
                }
            }
        }

        return candidates.values.toList()
    }

    /**
     * Checks if an IP address falls within a given CIDR subnet.
     */
    fun isIpInSubnet(ipStr: String, subnetAddr: Inet4Address, prefixLength: Int): Boolean {
        return try {
            val targetAddr = InetAddress.getByName(ipStr) as? Inet4Address ?: return false
            val targetInt = inet4AddressToInt(targetAddr)
            val subnetInt = inet4AddressToInt(subnetAddr)
            val mask = if (prefixLength == 0) 0 else (-1 shl (32 - prefixLength))
            (targetInt and mask) == (subnetInt and mask)
        } catch (_: Exception) {
            false
        }
    }

    /**
     * Generates all usable host IP addresses in a CIDR subnet.
     */
    fun generateSubnetIps(address: Inet4Address, prefixLength: Int): List<String> {
        val results = mutableListOf<String>()
        val ipInt = inet4AddressToInt(address)
        val mask = if (prefixLength == 0) 0 else (-1 shl (32 - prefixLength))
        val network = ipInt and mask
        val broadcast = network or mask.inv()

        for (hostInt in (network + 1) until broadcast) {
            if (hostInt != ipInt) {
                results.add(intToInet4AddressString(hostInt))
            }
        }
        return results
    }

    fun inet4AddressToInt(addr: Inet4Address): Int {
        val bytes = addr.address
        return ((bytes[0].toInt() and 0xFF) shl 24) or
                ((bytes[1].toInt() and 0xFF) shl 16) or
                ((bytes[2].toInt() and 0xFF) shl 8) or
                (bytes[3].toInt() and 0xFF)
    }

    fun intToInet4AddressString(value: Int): String {
        return "${(value ushr 24) and 0xFF}.${(value ushr 16) and 0xFF}.${(value ushr 8) and 0xFF}.${value and 0xFF}"
    }

    fun isValidIpv4(ip: String): Boolean {
        val parts = ip.split(".")
        if (parts.size != 4) return false
        return parts.all {
            val num = it.toIntOrNull() ?: return false
            num in 0..255
        }
    }
}
