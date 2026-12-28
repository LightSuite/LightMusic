#pragma once

#include <cstdint>

#include "playlist_sidebar.h"

// Shared MainWindow constants used across the split translation units.
constexpr uint64_t kVolumeIndicatorMs = 1200;
constexpr uint32_t kPlaylistVisibleColumnsMask =
    (uint32_t{ 1 } << PlaylistSidebar::FCOL_COUNT) - 1u;

// Interaction state groups reset by MainWindow::reset_interaction_state. Keep
// the per-site differences (drag, capture, list press/marquee) explicit.
constexpr unsigned kResetMouseTracking = 1u << 0;
constexpr unsigned kResetHoverId = 1u << 1;
constexpr unsigned kResetTransportHover = 1u << 2;
constexpr unsigned kResetSidebarRowHover = 1u << 3;
constexpr unsigned kResetPlaylistRowHover = 1u << 4;
constexpr unsigned kResetCrumbAndScrollHot = 1u << 5;
constexpr unsigned kResetPressed = 1u << 6;
constexpr unsigned kResetPressedId = 1u << 7;
constexpr unsigned kResetDrag = 1u << 8;
constexpr unsigned kResetDragMode = 1u << 9;
constexpr unsigned kResetListPress = 1u << 10;
constexpr unsigned kResetReleaseCapture = 1u << 11;
constexpr unsigned kResetListPressFlags = 1u << 12;
constexpr unsigned kResetWidgetHover = 1u << 13;
constexpr unsigned kResetPlaylistHover = 1u << 14;
constexpr unsigned kResetWidgetScrollbars = 1u << 15;
constexpr unsigned kResetSidebarHot = 1u << 16;
constexpr unsigned kResetPlaylistDragVisual = 1u << 17;
constexpr unsigned kResetHoverAll = kResetHoverId | kResetTransportHover |
                                    kResetSidebarRowHover | kResetPlaylistRowHover |
                                    kResetCrumbAndScrollHot;
