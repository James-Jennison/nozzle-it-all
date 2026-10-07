package com.nozzleitall.project

import org.junit.Assert.assertEquals
import org.junit.Test

class PurgeModelTest {
    @Test fun reproducesTheTwoAfcCalibrationPoints() {
        // E7 robot: measured waste 202.68 g (flushed 168.71 + tower 33.97) for 522 changes, 375 layers.
        assertEquals(202.68, PurgeModel.SINGLE_NOZZLE_AFC.wasteGrams(522, 375), 202.68 * 0.02)
        // Dry-run block: measured 3.14 g (flushed 0.91 + tower 2.23) for 3 changes, 120 layers; slicer reports 3.14 total waste.
        assertEquals(3.14, PurgeModel.SINGLE_NOZZLE_AFC.wasteGrams(3, 120), 3.14 * 0.10)
        assertEquals(2.23, PurgeModel.SINGLE_NOZZLE_AFC.towerG(3, 120), 0.05)
    }
    @Test fun towerIsPaidEvenWithoutChanges() {
        assertEquals(true, PurgeModel.SINGLE_NOZZLE_AFC.towerG(0, 100) > 1.0)
    }
    @Test fun toolchangerHasNoFlush() = assertEquals(0.0, PurgeModel.TOOLCHANGER.flushPerChangeG, 0.0)
}
