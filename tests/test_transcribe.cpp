// test_transcribe.cpp — reading the device's recordings and turning them into text
// (src/transcribe.h). The speech part runs when ALMANAC_TEST_SPEECH_MODEL names a whisper.cpp model
// (e.g. ggml-tiny.en.bin), on whisper.cpp's own sample, made into a recording as the device writes it.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <cmath>
#include <cstdio>

#include "transcribe.h"

extern "C" {
#include "os/adpcm.h"
#include "os/wav.h"
}

static int s_fail;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c);            \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)

// A recording as the device's Voice Memo writes it: our header, 256-byte IMA ADPCM blocks.
static void writeDeviceWav(const QString &path, const QVector<int16_t> &pcm)
{
    QByteArray data;
    adpcm_enc_t e = {0};
    QVector<int16_t> block(ADPCM_SAMPLES);
    for (int at = 0; at < pcm.size(); at += ADPCM_SAMPLES) {
        for (int i = 0; i < ADPCM_SAMPLES; i++) {
            block[i] = at + i < pcm.size() ? pcm[at + i] : 0;
        }
        uint8_t out[ADPCM_BLOCK];
        adpcm_encode(&e, block.constData(), out);
        data.append((const char *)out, ADPCM_BLOCK);
    }
    uint8_t hdr[WAV_HDR];
    wav_header(hdr, 16000, (uint32_t)data.size());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write((const char *)hdr, WAV_HDR);
    f.write(data);
}

static void writePcmWav(const QString &path, const QVector<int16_t> &pcm, int rate, int channels)
{
    QByteArray d = "RIFF____WAVEfmt ";
    char b[4];
    auto u32 = [&](quint32 v) { qToLittleEndian(v, b); d.append(b, 4); };
    auto u16 = [&](quint16 v) { qToLittleEndian(v, b); d.append(b, 2); };
    u32(16); u16(1); u16(channels); u32(rate); u32(rate * 2 * channels); u16(2 * channels); u16(16);
    d += "LIST"; u32(4); d += "INFO"; // a chunk to skip
    d += "data"; u32(pcm.size() * 2 * channels);
    for (int16_t s : pcm) {
        for (int c = 0; c < channels; c++) {
            u16((quint16)s);
        }
    }
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(d);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString dir = argc > 1 ? argv[1] : QDir::tempPath() + "/almanac-test-transcribe";
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    QString why;

    // A second of a 440 Hz tone, as the device records it.
    QVector<int16_t> tone(16000);
    for (int i = 0; i < tone.size(); i++) {
        tone[i] = (int16_t)(12000 * std::sin(2 * M_PI * 440 * i / 16000.0));
    }
    writeDeviceWav(dir + "/tone.wav", tone);
    double secs = 0;
    QVector<float> s = Transcribe::readWav(dir + "/tone.wav", &why, &secs);
    CHECK(s.size() >= 16000 && s.size() < 16000 + ADPCM_SAMPLES);
    CHECK(std::fabs(secs - 1.0) < 0.05);
    float peak = 0;
    double err = 0;
    for (int i = ADPCM_SAMPLES; i < 16000; i++) { // past the first block, where the steps settle
        peak = std::max(peak, std::fabs(s[i]));
        err += std::pow(s[i] - tone[i] / 32768.0f, 2);
    }
    err = std::sqrt(err / (16000 - ADPCM_SAMPLES));
    std::fprintf(stderr, "ADPCM error (rms): %.4f\n", err);
    CHECK(peak > 0.3f && peak < 0.4f);
    CHECK(err < 0.05); // ADPCM is close, not exact
    // A cut file: what it holds.
    QFile cut(dir + "/tone.wav");
    cut.open(QIODevice::ReadWrite);
    cut.resize(WAV_HDR + 10 * ADPCM_BLOCK + 100);
    cut.close();
    s = Transcribe::readWav(dir + "/tone.wav", &why);
    CHECK(s.size() == 10 * ADPCM_SAMPLES + adpcm_samples(100));

    // 16-bit PCM at 8 kHz in stereo, with a chunk before the samples: mixed, made 16 kHz.
    writePcmWav(dir + "/pcm.wav", QVector<int16_t>(8000, 16384), 8000, 2);
    s = Transcribe::readWav(dir + "/pcm.wav", &why, &secs);
    CHECK(std::abs(s.size() - 16000) <= 2 && std::fabs(secs - 1.0) < 0.01);
    CHECK(!s.isEmpty() && std::fabs(s[8000] - 0.5f) < 0.01f);
    // Not WAV, or a kind it does not read.
    QFile junk(dir + "/junk.wav");
    junk.open(QIODevice::WriteOnly);
    junk.write("not a wav at all");
    junk.close();
    why.clear();
    CHECK(Transcribe::readWav(dir + "/junk.wav", &why).isEmpty() && !why.isEmpty());
    CHECK(Transcribe::readWav(dir + "/none.wav", &why).isEmpty());

    CHECK(Transcribe::textFile("/card/PDA/voice/2026-12-06_15-30-12.wav") == "/card/PDA/voice/2026-12-06_15-30-12.txt");
    CHECK(Transcribe::textFile("/a/b.c.wav") == "/a/b.c.txt");
    CHECK(!Transcribe::isModelFile(dir + "/pcm.wav"));
    CHECK(Transcribe::models().size() >= 4 && Transcribe::modelUrl("base.en").endsWith("/ggml-base.en.bin"));
    CHECK(Transcribe::run(QVector<float>(16000), dir + "/pcm.wav", "auto", &why).isEmpty());

    // Speech: whisper.cpp's sample made into a device recording.
    const QString model = qEnvironmentVariable("ALMANAC_TEST_SPEECH_MODEL");
    const QString sample = qEnvironmentVariable("ALMANAC_TEST_SPEECH_SAMPLE");
    if (Transcribe::available() && QFileInfo::exists(model) && QFileInfo::exists(sample)) {
        CHECK(Transcribe::isModelFile(model));
        QVector<float> in = Transcribe::readWav(sample, &why);
        QVector<int16_t> pcm(in.size());
        for (int i = 0; i < in.size(); i++) {
            pcm[i] = (int16_t)std::lround(in[i] * 32767);
        }
        writeDeviceWav(dir + "/speech.wav", pcm);
        int last = -1;
        std::atomic<bool> stop{false};
        QString text = Transcribe::run(Transcribe::readWav(dir + "/speech.wav", &why), model, "auto", &why,
                                       [&](int p) { last = p; }, &stop);
        std::fprintf(stderr, "heard: %s", qPrintable(text));
        CHECK(text.toLower().contains("ask not what your country can do for you"));
        CHECK(last == 100);
        stop = true; // stopped at once
        CHECK(Transcribe::run(in, model, "auto", &why, {}, &stop).isEmpty() && why == "Cancelled.");
    } else {
        std::fprintf(stderr, "test_transcribe: no speech model given, speech not checked\n");
    }

    std::fprintf(stderr, s_fail ? "test_transcribe: %d failure(s)\n" : "test_transcribe: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
