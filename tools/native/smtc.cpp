#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include "media.h"
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;
namespace {
struct Apartment {
    Apartment() { winrt::init_apartment(); }
    ~Apartment() { winrt::uninit_apartment(); }
};
template <class T> auto bounded(T op) {
    if (op.wait_for(std::chrono::seconds(2)) != winrt::Windows::Foundation::AsyncStatus::Completed) {
        op.Cancel();
        throw QString("读取系统媒体超时");
    }
    return op.GetResults();
}
QString str(const winrt::hstring &s) { return QString::fromWCharArray(s.c_str(), int(s.size())); }
} // namespace
Sample windowsSample(QString selected, QString known) {
    Sample sample;
    try {
        thread_local Apartment apartment;
        thread_local auto manager = bounded(GlobalSystemMediaTransportControlsSessionManager::RequestAsync());
        auto current = manager.GetCurrentSession();
        if (selected.isEmpty() && current)
            selected = str(current.SourceAppUserModelId());
        for (auto s : manager.GetSessions()) {
            try {
                auto id = str(s.SourceAppUserModelId());
                auto info = s.GetPlaybackInfo();
                if (!info)
                    continue;
                auto props = bounded(s.TryGetMediaPropertiesAsync());
                if (!props)
                    continue;
                int state = int(info.PlaybackStatus());
                QString status = state == 4   ? "playing"
                                 : state == 5 ? "paused"
                                 : state == 6 ? "changing"
                                              : "stopped";
                Json obj{{"title", str(props.Title())},
                         {"artist", str(props.Artist())},
                         {"status", status},
                         {"id", id}};
                sample.sessions.append(obj);
                if (id != selected)
                    continue;
                auto timeline = s.GetTimelineProperties();
                if (!timeline)
                    continue;
                double rate = info.PlaybackRate() ? info.PlaybackRate().Value() : 1;
                auto duration = timeline.EndTime().count() / 10000;
                auto pos = timeline.Position().count() / 10000;
                auto age = (winrt::clock::now() - timeline.LastUpdatedTime()).count() / 10000;
                if (state == 4 && age >= 0 && age <= qMax<qint64>(300000, duration))
                    pos += qint64(age * rate);
                obj.remove("id");
                obj["session_id"] = id;
                obj["album"] = str(props.AlbumTitle());
                obj["position_ms"] = int(qBound<qint64>(0, pos, duration > 0 ? duration : 86400000));
                obj["duration_ms"] = int(qBound<qint64>(0, duration, 86400000));
                obj["rate"] = qBound(0., rate, 8.);
                obj["media_id"] = sha(QJsonDocument(Array{id, obj["title"], obj["artist"], obj["album"]})
                                          .toJson(QJsonDocument::Compact));
                sample.track = obj;
                sample.timestamp.start();
                if (obj["media_id"] == known || !props.Thumbnail())
                    continue;
                auto stream = bounded(props.Thumbnail().OpenReadAsync());
                auto n = stream.Size();
                if (!n || n > 4194304)
                    continue;
                DataReader reader(stream);
                if (bounded(reader.LoadAsync(unsigned(n))) != n)
                    continue;
                QByteArray buf(int(n), 0);
                auto ptr = reinterpret_cast<uint8_t *>(buf.data());
                reader.ReadBytes({ptr, ptr + n});
                sample.cover = buf;
            } catch (winrt::hresult_error const &e) {
                sample.error = str(e.message());
            } catch (QString e) {
                sample.error = e;
            }
        }
    } catch (winrt::hresult_error const &e) {
        sample.error = str(e.message());
    } catch (QString e) {
        sample.error = e;
    }
    return sample;
}
