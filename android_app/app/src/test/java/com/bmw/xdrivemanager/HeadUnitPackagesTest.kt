package com.bmw.xdrivemanager

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class HeadUnitPackagesTest {
    @Test
    fun carPlayPackageSpecMatchesReleaseArchive() {
        val cp = HeadUnitPackages.carPlay
        assertEquals("carplay-entrynav-0.1.0-armhf.tar", cp.defaultAssetName)
        assertEquals("carplay-entrynav-0.1.0", cp.defaultFolderName)
        assertEquals("/opt/cp/setup.sh", cp.setupScriptPath)
        assertTrue(cp.successMessage.contains("CarPlay"))
    }

    @Test
    fun sxDrivePackageSpecsMatchFAndG() {
        val f = HeadUnitPackages.sxDrive("f")
        assertEquals("sxdrive-f-release.tgz", f.defaultAssetName)
        assertEquals("sxdrive-stage-f", f.defaultFolderName)
        assertEquals("/opt/hmi/data/ro/Plugins/SXDriveG/setup.sh", f.setupScriptPath)

        val g = HeadUnitPackages.sxDrive("G")
        assertEquals("sxdrive-release.tgz", g.defaultAssetName)
        assertEquals("sxdrive-stage", g.defaultFolderName)
        assertEquals("/opt/hmi/data/ro/Plugins/SXDriveG/setup.sh", g.setupScriptPath)
    }
}
