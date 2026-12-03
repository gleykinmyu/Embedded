#include "http_cap.hpp"

bool http_head_cap(const ccam::devices::PtCaps &caps, Cap cap)
{
    switch (cap) {
    case Cap::AbsoluteAim:
        return caps.abs_pt;
    case Cap::AbsoluteAimSpeed:
        return caps.abs_pt_speed;
    case Cap::PresetMap:
        return caps.preset_map;
    case Cap::PresetOptions:
        return caps.preset_opts;
    case Cap::LimitSet:
        return caps.limit_ctrl;
    case Cap::LimitToggle:
        return caps.limit_toggle;
    case Cap::Tally:
        return caps.tally;
    case Cap::Fan:
        return caps.fan;
    case Cap::Wiper:
        return caps.wiper;
    case Cap::Washer:
        return caps.washer;
    case Cap::Wireless:
        return caps.wireless;
    case Cap::Option:
        return caps.option;
    case Cap::TiltSpan:
        return caps.tilt_range;
    case Cap::Heater:
        return caps.heater;
    case Cap::Defroster:
        return caps.defroster;
    case Cap::AimControl:
        return caps.pt_pos;
    case Cap::AimDisplayed:
        return caps.pos_disp;
    case Cap::Optics:
        return caps.lens_q;
    case Cap::ExposureReading:
        return caps.exposure_q;
    case Cap::Landing:
        return caps.landing;
    case Cap::HeadVersion:
        return caps.software_ver;
    case Cap::PowerCameraLink:
        return caps.power_cam_tx;
    default:
        return false;
    }
}

bool http_cam_cap(const ccam::devices::CamCaps &caps, Cap cap)
{
    switch (cap) {
    case Cap::HdDetail:
        return caps.hd_detail;
    case Cap::Negative:
        return caps.neg_pos;
    case Cap::Scan:
        return caps.field_frame;
    case Cap::Chroma:
        return caps.chroma;
    case Cap::BlackShade:
        return caps.black_shade;
    case Cap::Synchro:
        return caps.synchro;
    case Cap::BlackBalance:
        return caps.abc;
    case Cap::Paint:
        return caps.paint;
    case Cap::Genlock:
        return caps.genlock;
    case Cap::Gamma:
        return caps.gamma;
    case Cap::AgcCeiling:
        return caps.agc_max;
    case Cap::MasterDetail:
        return caps.total_dtl;
    case Cap::Monitor:
        return caps.monitor;
    case Cap::LensInterface:
        return caps.lens_h;
    case Cap::MenuLeftRight:
        return caps.menu_lr;
    default:
        return false;
    }
}
