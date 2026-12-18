// transcribe.cpp — see transcribe.h.
#include "transcribe.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <thread>

extern "C" {
#include "os/adpcm.h"
}

#ifdef ALMANAC_WHISPER
#include "whisper.h"
#endif

QList<Transcribe::Model> Transcribe::models()
{
    return {{"tiny.en", QObject::tr("Tiny, English only"), 75, true},
            {"tiny", QObject::tr("Tiny, any language"), 75, false},
            {"base.en", QObject::tr("Base, English only"), 142, true},
            {"base", QObject::tr("Base, any language"), 142, false},
            {"small.en", QObject::tr("Small, English only (slower, better)"), 466, true},
            {"small", QObject::tr("Small, any language (slower, better)"), 466, false}};
}

QString Transcribe::modelsFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/speech";
}

QString Transcribe::modelFile(const QString &id)
{
    return modelsFolder() + "/ggml-" + id + ".bin";
}

QString Transcribe::modelUrl(const QString &id)
{
    return "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-" + id + ".bin";
}

QString Transcribe::currentModelPath()
{
    QSettings s;
    QString own = s.value("speech/file").toString();
    if (!own.isEmpty()) {
        return QFileInfo::exists(own) ? own : QString();
    }
    QString f = modelFile(s.value("speech/model", "base.en").toString());
    return QFileInfo::exists(f) ? f : QString();
}

QString Transcribe::language()
{
    return QSettings().value("speech/language", "auto").toString();
}

bool Transcribe::isModelFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    QByteArray m = f.read(4);
    return m.size() == 4 && qFromLittleEndian<quint32>(m.constData()) == 0x67676d6c; // "ggml"
}

bool Transcribe::available()
{
#ifdef ALMANAC_WHISPER
    return true;
#else
    return false;
#endif
}

QString Transcribe::textFile(const QString &wavPath)
{
    // The same path with .txt for its ending (never made absolute: a drive letter on Windows).
    const int slash = (int)qMax(wavPath.lastIndexOf('/'), wavPath.lastIndexOf('\\'));
    const int dot = (int)wavPath.lastIndexOf('.');
    return (dot > slash + 1 ? wavPath.left(dot) : wavPath) + ".txt";
}

QVector<float> Transcribe::readWav(const QString &path, QString *why, double *seconds)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *why = QObject::tr("Cannot read %1.").arg(path);
        return {};
    }
    QByteArray d = f.readAll();
    auto u16 = [&](int at) { return qFromLittleEndian<quint16>(d.constData() + at); };
    auto u32 = [&](int at) { return qFromLittleEndian<quint32>(d.constData() + at); };
    if (d.size() < 12 || !d.startsWith("RIFF") || d.mid(8, 4) != "WAVE") {
        *why = QObject::tr("%1 is not a WAV file.").arg(QFileInfo(path).fileName());
        return {};
    }
    int format = 0, channels = 0, align = 0, bits = 0;
    quint32 rate = 0;
    qint64 dataAt = -1, dataLen = 0;
    for (qint64 at = 12; at + 8 <= d.size();) {
        QByteArray id = d.mid(at, 4);
        qint64 len = u32(at + 4);
        if (id == "fmt " && len >= 16 && at + 8 + 16 <= d.size()) {
            format = u16(at + 8);
            channels = u16(at + 10);
            rate = u32(at + 12);
            align = u16(at + 20);
            bits = u16(at + 22);
        } else if (id == "data") {
            dataAt = at + 8;
            dataLen = std::min<qint64>(len, d.size() - dataAt); // a cut file: what it holds
            break;
        }
        at += 8 + len + (len & 1);
    }
    if (dataAt < 0 || rate < 1000 || rate > 192000 || channels < 1 || channels > 2) {
        *why = QObject::tr("%1 is not a WAV file this can read.").arg(QFileInfo(path).fileName());
        return {};
    }
    QVector<float> in;
    const char *p = d.constData() + dataAt;
    if (format == 1 && bits == 16) {
        qint64 frames = dataLen / (2 * channels);
        in.resize((int)frames);
        for (qint64 i = 0; i < frames; i++) {
            int sum = 0;
            for (int c = 0; c < channels; c++) {
                sum += qFromLittleEndian<qint16>(p + (i * channels + c) * 2);
            }
            in[(int)i] = (float)sum / (32768.0f * channels);
        }
    } else if (format == 0x11 && channels == 1 && align >= 8 && align <= 8192) {
        QVector<int16_t> pcm(adpcm_samples(align));
        for (qint64 at = 0; at + 4 <= dataLen; at += align) {
            int len = (int)std::min<qint64>(align, dataLen - at);
            int n = adpcm_decode_n(reinterpret_cast<const uint8_t *>(p + at), len, pcm.data(), pcm.size());
            if (n < 0) {
                break; // a damaged block ends it
            }
            for (int i = 0; i < n; i++) {
                in.append(pcm[i] / 32768.0f);
            }
        }
    } else {
        *why = QObject::tr("%1: only 16-bit PCM and IMA ADPCM recordings can be read.").arg(QFileInfo(path).fileName());
        return {};
    }
    if (seconds) {
        *seconds = (double)in.size() / rate;
    }
    if (rate == 16000) {
        return in;
    }
    // To 16 kHz: a straight line between neighbours (after a box average when going down).
    const double step = (double)rate / 16000.0;
    QVector<float> src = in;
    if (step > 1.5) {
        int w = (int)step;
        for (int i = 0; i < in.size(); i++) {
            float s = 0;
            int n = 0;
            for (int k = std::max(0, i - w / 2); k <= std::min((int)in.size() - 1, i + w / 2); k++, n++) {
                s += in[k];
            }
            src[i] = s / n;
        }
    }
    QVector<float> out((int)(src.size() / step));
    for (int i = 0; i < out.size(); i++) {
        double x = i * step;
        int a = (int)x;
        int b = std::min(a + 1, (int)src.size() - 1);
        float t = (float)(x - a);
        out[i] = src[a] * (1 - t) + src[b] * t;
    }
    return out;
}

#ifdef ALMANAC_WHISPER
namespace
{
struct Watch {
    const Transcribe::Progress *progress;
    const std::atomic<bool> *cancel;
};

void quiet(enum ggml_log_level, const char *, void *)
{
}
} // namespace
#endif

QString Transcribe::run(const QVector<float> &samples, const QString &modelPath, const QString &lang, QString *why,
                        const Progress &progress, const std::atomic<bool> *cancel)
{
#ifndef ALMANAC_WHISPER
    Q_UNUSED(samples);
    Q_UNUSED(modelPath);
    Q_UNUSED(lang);
    Q_UNUSED(progress);
    Q_UNUSED(cancel);
    *why = QObject::tr("This copy of Almanac Desktop was built without speech recognition.");
    return {};
#else
    if (!isModelFile(modelPath)) {
        *why = QObject::tr("No speech model is there yet (Voice ▸ Speech Model…).");
        return {};
    }
    if (samples.size() < 1600) {
        *why = QObject::tr("The recording is too short.");
        return {};
    }
    whisper_log_set(quiet, nullptr);
    whisper_context_params cp = whisper_context_default_params();
    cp.use_gpu = false;
    whisper_context *ctx = whisper_init_from_file_with_params(QFile::encodeName(modelPath).constData(), cp);
    if (!ctx) {
        *why = QObject::tr("The speech model could not be loaded (%1).").arg(QFileInfo(modelPath).fileName());
        return {};
    }
    whisper_full_params wp = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    wp.n_threads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    wp.print_progress = false;
    wp.print_realtime = false;
    wp.print_timestamps = false;
    wp.print_special = false;
    wp.no_context = true;
    wp.suppress_blank = true;
    QByteArray code = (whisper_is_multilingual(ctx) ? lang : QString("en")).toLatin1();
    if (code.isEmpty()) {
        code = "auto";
    }
    wp.language = code.constData();
    wp.detect_language = false;
    Watch w{&progress, cancel};
    wp.progress_callback = [](whisper_context *, whisper_state *, int pct, void *u) {
        auto *w = static_cast<Watch *>(u);
        if (*w->progress) {
            (*w->progress)(pct);
        }
    };
    wp.progress_callback_user_data = &w;
    wp.abort_callback = [](void *u) {
        auto *w = static_cast<Watch *>(u);
        return w->cancel && w->cancel->load();
    };
    wp.abort_callback_user_data = &w;
    int r = whisper_full(ctx, wp, samples.constData(), samples.size());
    QString text;
    if (cancel && cancel->load()) {
        *why = QObject::tr("Cancelled.");
    } else if (r != 0) {
        *why = QObject::tr("Speech recognition failed (%1).").arg(r);
    } else {
        int64_t lastEnd = -1;
        for (int i = 0, n = whisper_full_n_segments(ctx); i < n; i++) {
            QString seg = QString::fromUtf8(whisper_full_get_segment_text(ctx, i)).trimmed();
            if (seg.isEmpty() || (seg.startsWith('[') && seg.endsWith(']')) ||
                (seg.startsWith('(') && seg.endsWith(')'))) {
                continue; // "[BLANK_AUDIO]", "(music)"
            }
            int64_t t0 = whisper_full_get_segment_t0(ctx, i), t1 = whisper_full_get_segment_t1(ctx, i);
            if (!text.isEmpty()) {
                text += (lastEnd >= 0 && t0 - lastEnd > 150) ? "\n\n" : " "; // a pause over 1.5 s
            }
            text += seg;
            lastEnd = t1;
        }
        if (text.isEmpty()) {
            *why = QObject::tr("No speech was heard in it.");
        }
    }
    whisper_free(ctx);
    if (progress && !text.isEmpty()) {
        progress(100);
    }
    return text.isEmpty() ? QString() : text + "\n";
#endif
}
