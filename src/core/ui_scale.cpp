#include "ui_scale.h"

#include <algorithm>
#include <cmath>

namespace {

// 1080p desktop work area (1080 minus taskbar): the 96-DPI baseline.
constexpr int kBaselineWorkHeight = 1040;
constexpr double kMaxWorkFillPercent = 96.0;
// Custom caption reserve at 96 DPI, scaled by the real monitor DPI.
constexpr double kCaptionReserveAt96 = 36.0;
constexpr int kMinUiDpi = 48;
constexpr int kMaxUiDpi = 240;

} // namespace

int resolve_ui_dpi(int monitor_dpi, int work_width, int work_height,
                   int logical_width, int logical_height)
{
    if (monitor_dpi <= 0)
        monitor_dpi = 96;
    if (work_width <= 0 || work_height <= 0 || logical_width <= 0 || logical_height <= 0)
        return monitor_dpi;

    const double monitor_scale_dpi = static_cast<double>(monitor_dpi);
    const double resolution_dpi =
        96.0 * static_cast<double>(work_height) / static_cast<double>(kBaselineWorkHeight);
    // Never below the user's Windows scaling; grow with screen resolution.
    double dpi = std::max(monitor_scale_dpi, resolution_dpi);

    // Keep the whole window inside the work area (caption included) so small
    // laptop panels get a proportionally compact layout instead of clipping.
    const double caption_reserve = kCaptionReserveAt96 * monitor_scale_dpi / 96.0;
    const double max_content_height =
        static_cast<double>(work_height) * kMaxWorkFillPercent / 100.0 - caption_reserve;
    const double fit_dpi = 96.0 * max_content_height / static_cast<double>(logical_height);
    if (fit_dpi > 0.0)
        dpi = std::min(dpi, fit_dpi);

    dpi = std::clamp(dpi, static_cast<double>(kMinUiDpi), static_cast<double>(kMaxUiDpi));
    return std::max(1, static_cast<int>(std::lround(dpi)));
}
