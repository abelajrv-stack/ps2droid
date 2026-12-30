package com.ps2droid.emu

import com.virtualapplications.play.InputManagerConstants

object GamepadButtons {
    const val UP       = 1 shl 0
    const val DOWN     = 1 shl 1
    const val LEFT     = 1 shl 2
    const val RIGHT    = 1 shl 3
    const val CROSS    = 1 shl 4
    const val CIRCLE   = 1 shl 5
    const val SQUARE   = 1 shl 6
    const val TRIANGLE = 1 shl 7
    const val START    = 1 shl 8
    const val SELECT   = 1 shl 9
    const val L1       = 1 shl 10
    const val R1       = 1 shl 11
    const val L2       = 1 shl 12
    const val R2       = 1 shl 13
    const val L3       = 1 shl 14
    const val R3       = 1 shl 15

    fun toPlayButton(bit: Int): Int? = when (bit) {
        UP -> InputManagerConstants.BUTTON_UP
        DOWN -> InputManagerConstants.BUTTON_DOWN
        LEFT -> InputManagerConstants.BUTTON_LEFT
        RIGHT -> InputManagerConstants.BUTTON_RIGHT
        CROSS -> InputManagerConstants.BUTTON_CROSS
        CIRCLE -> InputManagerConstants.BUTTON_CIRCLE
        SQUARE -> InputManagerConstants.BUTTON_SQUARE
        TRIANGLE -> InputManagerConstants.BUTTON_TRIANGLE
        START -> InputManagerConstants.BUTTON_START
        SELECT -> InputManagerConstants.BUTTON_SELECT
        L1 -> InputManagerConstants.BUTTON_L1
        R1 -> InputManagerConstants.BUTTON_R1
        L2 -> InputManagerConstants.BUTTON_L2
        R2 -> InputManagerConstants.BUTTON_R2
        L3 -> InputManagerConstants.BUTTON_L3
        R3 -> InputManagerConstants.BUTTON_R3
        else -> null
    }
}
