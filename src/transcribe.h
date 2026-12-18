// transcribe.h — voice memos as text, on this computer only (whisper.cpp, MIT; nothing is sent
// anywhere). The device's recordings (PDA/voice/*.wav, IMA ADPCM 16 kHz) or other mono/stereo
// 16-bit WAV files are read into 16 kHz samples and given to a Whisper model the user downloads
// once (Voice ▸ Speech Model…). The text is kept beside the recording as PDA/voice/<name>.txt
// (plain UTF-8), where the device finds it too (os/docs/audio.md "Transcripts").
#pragma once

#include <QList>
#include <QString>
#include <QVector>
#include <atomic>
#include <functional>

namespace Transcribe
{

// A Whisper model in whisper.cpp's file format (ggml), from its makers' download page.
struct Model {
    QString id;      // "base.en"
    QString title;   // "Base, English only"
    int megabytes;   // the download's size
    bool english;    // English only (faster, better for English)
};

// The models offered, smallest first.
QList<Model> models();
// The folder downloads go to (the app's data folder, "speech").
QString modelsFolder();
// The file a model is kept in, and the address it downloads from.
QString modelFile(const QString &id);
QString modelUrl(const QString &id);
// The model to use: the one chosen in Speech Model…, or a file the user picked; empty if none is
// there yet.
QString currentModelPath();
// The language spoken ("auto" finds it; else a code such as "en", "de"). English-only models
// always take English.
QString language();
// Looks like a whisper.cpp model file (its first bytes).
bool isModelFile(const QString &path);

// Built with whisper.cpp (else transcribing says so).
bool available();

// The samples of a WAV file at 16 kHz, -1..1 (mono: stereo is mixed). Empty with `why` on a file
// it cannot read (only PCM 16-bit and IMA ADPCM are known).
QVector<float> readWav(const QString &path, QString *why, double *seconds = nullptr);

// Called with 0..100 while it works.
using Progress = std::function<void(int percent)>;

// The text spoken in the samples, with a paragraph where Whisper pauses. Empty with `why` if it
// failed or `cancel` became true. Runs on the calling thread: call it from a worker.
QString run(const QVector<float> &samples, const QString &modelPath, const QString &lang, QString *why,
            const Progress &progress = {}, const std::atomic<bool> *cancel = nullptr);

// Where the text of a recording is kept: beside it, .txt for .wav.
QString textFile(const QString &wavPath);

} // namespace Transcribe
