// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Amber.Mpris 1.0

MprisPlayer {
    serviceName: "ifish"
    identity: "iFish"
    desktopEntry: "harbour-guest-panel"
    canControl: true
    canPlay: true
    canPause: true
    canGoNext: true
    canGoPrevious: true
    playbackStatus: guestPlaying ? Mpris.Playing : Mpris.Paused
    // Consumer page usages as in PanelLink.java.
    onPlayRequested: homeOverlay.mediaKey(0xb0)
    onPauseRequested: homeOverlay.mediaKey(0xb1)
    onPlayPauseRequested: homeOverlay.mediaKey(0xcd)
    onPreviousRequested: homeOverlay.mediaKey(0xb6)
    onNextRequested: homeOverlay.mediaKey(0xb5)
    onStopRequested: homeOverlay.mediaKey(0xb1)
}
