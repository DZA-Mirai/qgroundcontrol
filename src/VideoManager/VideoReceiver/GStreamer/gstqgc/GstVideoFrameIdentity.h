#pragma once

#include <QtCore/QDebug>
#include <QtCore/QtEndian>
#include <gst/gst.h>
#include <optional>

#include "VideoFramePresentation.h"
#if GST_CHECK_VERSION(1, 22, 0)
#include <cstring>
#include <gst/video/video-sei.h>
#endif

namespace GstQgc {

using FrameIdentity = VideoFrameIdentity;

inline std::optional<FrameIdentity> readFrameIdentity([[maybe_unused]] GstBuffer* buffer)
{
#if GST_CHECK_VERSION(1, 22, 0)
    constexpr guint8 kUuid[] = {0xe3, 0x77, 0xdc, 0x86, 0xa0, 0xc4, 0x44, 0xf3,
                                0xb5, 0xbb, 0xe1, 0x9c, 0x2a, 0xf2, 0xfe, 0x24};
    constexpr gsize kPayloadSize = 1 + 2 * sizeof(quint64);
    constexpr guint8 kVersion = 1;
    std::optional<FrameIdentity> identity;
    gpointer state = nullptr;
    while (const GstMeta* meta =
               gst_buffer_iterate_meta_filtered(buffer, &state, GST_VIDEO_SEI_USER_DATA_UNREGISTERED_META_API_TYPE)) {
        const auto* sei = reinterpret_cast<const GstVideoSEIUserDataUnregisteredMeta*>(meta);
        if (std::memcmp(sei->uuid, kUuid, sizeof(kUuid)) != 0) {
            continue;
        }
        if (identity || sei->size != kPayloadSize || !sei->data || sei->data[0] != kVersion) {
            return std::nullopt;
        }
        identity = FrameIdentity{qFromBigEndian<quint64>(sei->data + 1),
                                 qFromBigEndian<quint64>(sei->data + 1 + sizeof(quint64))};
    }
    return identity;
#else
    return std::nullopt;
#endif
}

inline bool seiDiagnosticsEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("QGC_SEI_DIAGNOSTICS") == 1;
    return enabled;
}

inline void logFrameIdentity(const char* stage, GstBuffer* buffer, const std::optional<FrameIdentity>& identity)
{
    auto log = qInfo().noquote().nospace();
    log << '[' << stage << "] pts_ns=";
    if (GST_BUFFER_PTS_IS_VALID(buffer)) {
        log << GST_BUFFER_PTS(buffer);
    } else {
        log << "N/A";
    }
    if (identity) {
        log << " run_id=" << identity->runId << " frame_id=" << identity->frameId << " sei=OK";
    } else {
        log << " sei=N/A";
    }
}

inline void probeFrameIdentity(GstPad* pad, const char* stage)
{
    gst_pad_add_probe(
        pad, GST_PAD_PROBE_TYPE_BUFFER,
        [](GstPad*, GstPadProbeInfo* info, gpointer data) {
            if (GstBuffer* buffer = gst_pad_probe_info_get_buffer(info)) {
                logFrameIdentity(static_cast<const char*>(data), buffer, readFrameIdentity(buffer));
            }
            return GST_PAD_PROBE_OK;
        },
        g_strdup(stage), g_free);
}

}  // namespace GstQgc
