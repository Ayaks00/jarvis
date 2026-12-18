// Голосовой вывод: Windows.Media.SpeechSynthesis (те же голоса, что у Рассказчика), воспроизведение через PlaySound.
#include "speech.h"
#include "common.h"
#include <mmsystem.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.SpeechSynthesis.h>
#include <winrt/Windows.Storage.Streams.h>
using namespace winrt::Windows::Media::SpeechSynthesis;
using namespace winrt::Windows::Storage::Streams;
#endif

std::string speakable(const std::string& answer) {
    std::string out;
    bool code = false;
    for (size_t i = 0; i < answer.size(); ++i) {
        if (answer.compare(i, 3, "```") == 0) {  // блок кода не читаем
            code = !code;
            i += 2;
            continue;
        }
        if (code) continue;
        if (answer.compare(i, 4, "http") == 0) {  // ссылку пропускаем до пробела
            while (i < answer.size() && !std::isspace((unsigned char)answer[i])) ++i;
            out += ' ';
            continue;
        }
        char c = answer[i];
        if (c == '*' || c == '#' || c == '`' || c == '_' || c == '>' || c == '|' || c == '~') c = ' ';
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > 600) {  // обрезаем по концу предложения, чтобы не читать простыню
        std::string cut = clip(out, 600);
        size_t end = cut.find_last_of(".!?");
        out = end != std::string::npos && end > 150 ? cut.substr(0, end + 1) : cut;
    }
    return out;
}

#ifdef _MSC_VER
namespace {
struct Wav { int rate = 0, channels = 0, bits = 0; const uint8_t* data = nullptr; size_t size = 0; };

bool parseWav(const std::vector<uint8_t>& b, Wav& w) {
    if (b.size() < 44 || std::memcmp(b.data(), "RIFF", 4) || std::memcmp(b.data() + 8, "WAVE", 4)) return false;
    size_t pos = 12;
    while (pos + 8 <= b.size()) {
        uint32_t sz;
        std::memcpy(&sz, &b[pos + 4], 4);
        if (!std::memcmp(&b[pos], "fmt ", 4) && pos + 8 + 16 <= b.size()) {
            uint16_t ch, bits;
            uint32_t rate;
            std::memcpy(&ch, &b[pos + 10], 2);
            std::memcpy(&rate, &b[pos + 12], 4);
            std::memcpy(&bits, &b[pos + 22], 2);
            w.channels = ch;
            w.rate = (int)rate;
            w.bits = bits;
        } else if (!std::memcmp(&b[pos], "data", 4)) {
            w.data = &b[pos + 8];
            w.size = std::min<size_t>(sz, b.size() - pos - 8);
            break;
        }
        pos += 8 + (size_t)sz + (sz & 1);
    }
    return w.rate > 0 && w.data && w.bits == 16 && w.channels >= 1;
}

// Синтез в отдельном потоке с собственной многопоточной квартирой: у вызывающего потока COM уже однопоточный.
bool synthesize(const std::string& text, double rate, const std::string& voiceName, std::vector<uint8_t>& out) {
    bool ok = false;
    std::thread worker([&] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            SpeechSynthesizer synth;
            VoiceInformation chosen{nullptr};
            for (auto const& v : SpeechSynthesizer::AllVoices()) {
                std::wstring lang = v.Language().c_str(), name = v.DisplayName().c_str();
                if (!voiceName.empty()) {
                    if (name.find(wide(voiceName)) != std::wstring::npos) { chosen = v; break; }
                    continue;
                }
                if (lang.rfind(L"ru", 0) == 0 && (!chosen || (v.Gender() == VoiceGender::Male && chosen.Gender() != VoiceGender::Male)))
                    chosen = v;  // русский голос, мужской предпочтительнее
            }
            if (chosen) synth.Voice(chosen);
            try { synth.Options().SpeakingRate(rate); } catch (...) {}
            auto stream = synth.SynthesizeTextToStreamAsync(winrt::hstring(wide(text))).get();
            uint32_t size = (uint32_t)stream.Size();
            DataReader reader(stream.GetInputStreamAt(0));
            reader.LoadAsync(size).get();
            out.resize(size);
            reader.ReadBytes(winrt::array_view<uint8_t>(out));
            ok = size > 44;
        } catch (...) {
            ok = false;
        }
    });
    worker.join();
    return ok;
}
}  // namespace

bool speak(const std::string& text, double rate, const std::string& voiceName,
           const std::function<bool()>& cancelled, const std::function<void(float)>& level) {
    if (text.empty()) return false;
    std::vector<uint8_t> wav;
    if (!synthesize(text, rate, voiceName, wav)) return false;
    Wav w;
    if (!parseWav(wav, w)) return false;
    const size_t frames = w.size / (2 * (size_t)w.channels);
    const double seconds = (double)frames / w.rate;
    if (cancelled()) return true;
    if (!PlaySoundW((LPCWSTR)wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT)) return false;
    const auto start = std::chrono::steady_clock::now();
    while (true) {
        double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (now >= seconds + 0.1) break;
        if (cancelled()) {
            PlaySoundW(nullptr, nullptr, SND_PURGE);
            break;
        }
        // громкость в окне 40 мс вокруг текущей позиции воспроизведения
        size_t centre = (size_t)(now * w.rate), win = (size_t)(0.04 * w.rate), from = centre, to = std::min(frames, centre + win);
        double sum = 0;
        const int16_t* s = (const int16_t*)w.data;
        for (size_t i = from; i < to; ++i) {
            double v = s[i * w.channels] / 32768.0;
            sum += v * v;
        }
        float rms = to > from ? (float)std::sqrt(sum / (to - from)) : 0.0f;
        level(std::min(1.0f, rms * 7.0f));
        Sleep(20);
    }
    level(0);
    return true;
}
#else
bool speak(const std::string&, double, const std::string&, const std::function<bool()>&,
           const std::function<void(float)>&) {
    return false;  // голосовой вывод собран только под MSVC
}
#endif
