// SceneEngine.h - shader "scenes" and the music listener for the Stillframe player.
//
// A scene is a small HLSL file that defines:
//
//     float3 scene(float2 uv, float2 px)    // uv: 0..1 (origin bottom-left), px: pixel position
//
// and may use the built-ins below. Settings are declared in comments at the top:
//
//     // @name     Aurora
//     // @desc     Northern lights that breathe with your music
//     // @audio    (scene reacts to sound: the player listens only while it plays)
//     // @mouse    (scene reacts to the mouse)
//     // @lines    900   (draw at most this many lines and let Windows scale it up: for costly scenes)
//     // @fps      20    (slow scenes look the same with fewer frames)
//     // @param    glow   float  1.0  0.2 2.0  "Glow"
//     // @param    tint   color  #7cf2c8       "Colour"
//
// Each @param becomes a macro: P_glow (float) or P_tint (float3).
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "ole32.lib")

namespace scene {

struct Param
{
    std::wstring name, label;
    bool   color = false;
    float  def[3] = { 0, 0, 0 };
    float  minV = 0, maxV = 1;
};

struct Meta
{
    std::wstring name, desc;
    bool audio = false, mouse = false;
    int  lines = 0;                  // 0 = full resolution
    int  fps = 0;                    // 0 = as set in the app
    std::vector<Param> params;
};

// Constant buffer shared with every scene (keep 16-byte aligned).
struct Constants
{
    float resolution[2]; float time; float frame;
    float mouse[4];                  // xy 0..1 on this screen (bottom-left origin), z = 1 if inside
    float audio[16];                 // 16 frequency bands, bass first, 0..1
    float params[8][4];              // @param values
    float brightness, saturation, bass, level;
};
static_assert(sizeof(Constants) % 16 == 0, "cbuffer size");

inline std::string ToUtf8(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring FromUtf8(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

inline bool ReadFileUtf8(const std::wstring& path, std::string& out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < 1024 * 1024;   // scenes are small
    if (ok)
    {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size();
    }
    CloseHandle(h);
    if (ok && out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF) out.erase(0, 3);   // BOM
    return ok;
}

inline bool ParseColor(const std::string& s, float rgb[3])
{
    unsigned v = 0;
    if (s.size() == 7 && s[0] == '#' && sscanf_s(s.c_str() + 1, "%x", &v) == 1)
    {
        rgb[0] = ((v >> 16) & 255) / 255.f; rgb[1] = ((v >> 8) & 255) / 255.f; rgb[2] = (v & 255) / 255.f;
        return true;
    }
    return false;
}

inline Meta ParseMeta(const std::string& src)
{
    Meta m;
    size_t pos = 0;
    while (pos < src.size())
    {
        size_t end = src.find('\n', pos);
        if (end == std::string::npos) end = src.size();
        std::string line = src.substr(pos, end - pos);
        pos = end + 1;
        size_t at = line.find("// @");
        if (at == std::string::npos) continue;
        std::string rest = line.substr(at + 4);
        while (!rest.empty() && (rest.back() == '\r' || rest.back() == ' ')) rest.pop_back();
        auto word = [&](std::string& r) {
            size_t b = r.find_first_not_of(' ');
            if (b == std::string::npos) { r.clear(); return std::string(); }
            r = r.substr(b);
            if (r[0] == '"') { size_t q = r.find('"', 1); std::string w = r.substr(1, q - 1); r = q == std::string::npos ? "" : r.substr(q + 1); return w; }
            size_t e = r.find(' ');
            std::string w = r.substr(0, e);
            r = e == std::string::npos ? "" : r.substr(e);
            return w;
        };
        std::string key = word(rest);
        if (key == "name") { size_t b = rest.find_first_not_of(' '); m.name = FromUtf8(b == std::string::npos ? "" : rest.substr(b)); }
        else if (key == "desc") { size_t b = rest.find_first_not_of(' '); m.desc = FromUtf8(b == std::string::npos ? "" : rest.substr(b)); }
        else if (key == "audio") m.audio = true;
        else if (key == "mouse") m.mouse = true;
        else if (key == "lines") m.lines = std::max(0, atoi(word(rest).c_str()));
        else if (key == "fps") m.fps = std::max(0, atoi(word(rest).c_str()));
        else if (key == "param" && m.params.size() < 8)
        {
            Param p;
            p.name = FromUtf8(word(rest));
            std::string type = word(rest);
            p.color = type == "color";
            std::string def = word(rest);
            if (p.color) ParseColor(def, p.def);
            else
            {
                p.def[0] = static_cast<float>(atof(def.c_str()));
                std::string mn = word(rest), mx = word(rest);
                p.minV = static_cast<float>(atof(mn.c_str()));
                p.maxV = mx.empty() ? 1.f : static_cast<float>(atof(mx.c_str()));
            }
            p.label = FromUtf8(word(rest));
            if (p.label.empty()) p.label = p.name;
            bool valid = !p.name.empty();
            for (wchar_t c : p.name) valid &= (iswalnum(c) || c == L'_');
            if (valid) m.params.push_back(p);
        }
    }
    return m;
}

// The code every scene is wrapped in.
inline std::string Header(const Meta& m)
{
    std::string h = R"(
cbuffer SF : register(b0)
{
    float2 iResolution; float iTime; float iFrame;
    float4 iMouse;
    float4 sfAudio[4];
    float4 sfParam[8];
    float sfBrightness; float sfSaturation; float iBass; float iLevel;
};
float audio(int band) { band = clamp(band, 0, 15); return sfAudio[band >> 2][band & 3]; }
float hash21(float2 p) { p = frac(p * float2(123.34, 456.21)); p += dot(p, p + 45.32); return frac(p.x * p.y); }
Texture2D<float> sfNoise : register(t0); SamplerState sfWrap : register(s0);   // 256 x 256 random values: far cheaper than hashing four corners
float noise2(float2 p) { float2 i = floor(p), f = p - i; f = f * f * (3 - 2 * f);
    float4 g = sfNoise.Gather(sfWrap, (i + 1) / 256); return lerp(lerp(g.w, g.z, f.x), lerp(g.x, g.y, f.x), f.y); }
float fbm(float2 p) { float v = 0, a = 0.5; [unroll] for (int i = 0; i < 5; i++) { v += a * noise2(p); p = p * 2.03 + 17.1; a *= 0.5; } return v; }
float3 hsv2rgb(float3 c) { float3 p = abs(frac(c.xxx + float3(1, 2.0 / 3, 1.0 / 3)) * 6 - 3); return c.z * lerp(1, saturate(p - 1), c.y); }
float2 hash22(float2 p) { float a = hash21(p); return float2(a, hash21(p + a * 17.3 + 3.1)); }
float3 film1(float3 x) { return saturate(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14)); }
float3 filmic(float3 x) { x = max(x, 0.0); float m = max(max(x.r, x.g), max(x.b, 1e-4)); return lerp(film1(x), x / m * film1(m), 0.6); }   // bright light rolls off like on film, and keeps its colour
#define PI 3.14159265
)";
    for (size_t i = 0; i < m.params.size(); ++i)
        h += "#define P_" + ToUtf8(m.params[i].name) + (m.params[i].color ? " sfParam[" + std::to_string(i) + "].rgb\n"
                                                                            : " sfParam[" + std::to_string(i) + "].x\n");
    h += "#line 1\n";
    return h;
}

inline const char* Footer()
{
    return R"(
float4 SF_Main(float4 pos : SV_Position) : SV_Target
{
    float2 px = float2(pos.x, iResolution.y - pos.y);
    float3 c = scene(px / iResolution, px);
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = lerp(float3(l, l, l), c, sfSaturation) * sfBrightness;
    c += (frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715)))) - 0.5) / 255;   // dither: no bands in dark gradients
    return float4(saturate(c), 1);
}
)";
}

// Compile a scene file. On failure `error` holds the compiler's first message.
inline bool Compile(ID3D11Device* dev, const std::wstring& path, Meta& meta, ID3D11PixelShader** ps, std::wstring& error)
{
    std::string src;
    if (!ReadFileUtf8(path, src)) { error = L"The scene file can't be read."; return false; }
    meta = ParseMeta(src);
    std::string full = Header(meta) + src + Footer();
    ID3DBlob* code = nullptr; ID3DBlob* errs = nullptr;
    HRESULT hr = D3DCompile(full.c_str(), full.size(), "scene", nullptr, nullptr, "SF_Main", "ps_5_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errs);
    if (FAILED(hr))
    {
        std::string e = errs ? std::string(static_cast<const char*>(errs->GetBufferPointer()), errs->GetBufferSize()) : "compile error";
        size_t nl = e.find('\n');
        error = FromUtf8(e.substr(0, nl));
        if (errs) errs->Release();
        return false;
    }
    if (errs) errs->Release();
    hr = dev->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, ps);
    code->Release();
    return SUCCEEDED(hr);
}

// The random values behind noise2, always the same ones. Bind with BindNoise before drawing a scene.
inline bool CreateNoise(ID3D11Device* dev, ID3D11ShaderResourceView** srv, ID3D11SamplerState** wrap)
{
    std::vector<unsigned short> v(256 * 256);
    unsigned x = 2463534242u;
    for (auto& o : v) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; o = static_cast<unsigned short>(x >> 16); }
    D3D11_TEXTURE2D_DESC td = { 256, 256, 1, 1, DXGI_FORMAT_R16_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_SUBRESOURCE_DATA init = { v.data(), 512, 0 };
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    ID3D11Texture2D* tex = nullptr;
    bool ok = SUCCEEDED(dev->CreateTexture2D(&td, &init, &tex)) && SUCCEEDED(dev->CreateShaderResourceView(tex, nullptr, srv)) &&
              SUCCEEDED(dev->CreateSamplerState(&sd, wrap));
    if (tex) tex->Release();
    return ok;
}

// Fill parameter values: saved settings ("param.<name>" -> "0.5" or "#rrggbb"), else defaults.
inline void FillParams(const Meta& m, const std::map<std::wstring, std::wstring>& saved, float out[8][4])
{
    for (size_t i = 0; i < 8; ++i) for (int k = 0; k < 4; ++k) out[i][k] = 0;
    for (size_t i = 0; i < m.params.size(); ++i)
    {
        const Param& p = m.params[i];
        float v[3] = { p.def[0], p.def[1], p.def[2] };
        auto it = saved.find(L"param." + p.name);
        if (it != saved.end())
        {
            if (p.color) ParseColor(ToUtf8(it->second), v);
            else { v[0] = static_cast<float>(_wtof(it->second.c_str())); v[0] = std::fmin(p.maxV, std::fmax(p.minV, v[0])); }
        }
        out[i][0] = v[0]; out[i][1] = v[1]; out[i][2] = v[2];
    }
}

// ===========================================================================
// Music listener: WASAPI loopback of whatever the PC is playing, 16 log bands.
// Runs only while a playing scene asks for @audio.
// ===========================================================================
class Listener
{
public:
    void Start()
    {
        if (m_thread) return;
        m_stop = false;
        m_thread = CreateThread(nullptr, 0, &Listener::Proc, this, 0, nullptr);
        if (m_thread) SetThreadPriority(m_thread, THREAD_PRIORITY_BELOW_NORMAL);
    }
    void Stop()
    {
        if (!m_thread) return;
        m_stop = true;
        WaitForSingleObject(m_thread, 2000);
        CloseHandle(m_thread);
        m_thread = nullptr;
        std::lock_guard<std::mutex> g(m_mx);
        for (auto& b : m_bands) b = 0;
        m_level = m_bass = 0;
    }
    bool Running() const { return m_thread != nullptr; }
    long Error() const { return m_error; }
    int  Stage() const { return m_stage; }
    long Packets() const { return m_packets; }
    float MaxSample() const { return m_maxSample; }
    long SilentFrames() const { return m_silent; }
    void Read(float bands[16], float& bass, float& level)
    {
        std::lock_guard<std::mutex> g(m_mx);
        for (int i = 0; i < 16; ++i) bands[i] = m_bands[i];
        bass = m_bass; level = m_level;
    }

private:
    static DWORD WINAPI Proc(LPVOID p) { static_cast<Listener*>(p)->Run(); return 0; }

    void Run()
    {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
        // Capture() returns when the sound device goes away or changes: wait a second, use the new one.
        while (!m_stop)
        {
            Capture();
            for (int i = 0; i < 20 && !m_stop; ++i) Sleep(50);
        }
        CoUninitialize();
    }

    static bool IsDefaultDevice(IMMDeviceEnumerator* en, IMMDevice* dev)
    {
        IMMDevice* now = nullptr; LPWSTR a = nullptr; LPWSTR b = nullptr;
        bool same = SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &now)) &&
                    SUCCEEDED(now->GetId(&a)) && SUCCEEDED(dev->GetId(&b)) && !wcscmp(a, b);
        CoTaskMemFree(a); CoTaskMemFree(b);
        if (now) now->Release();
        return same;
    }

    void Capture()
    {
        IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* client = nullptr;
        IAudioCaptureClient* cap = nullptr; WAVEFORMATEX* fmt = nullptr;
        HRESULT hr = S_OK;
        auto step = [&](HRESULT r, int stage) { if (FAILED(r)) { hr = r; m_error = static_cast<long>(r); m_stage = stage; } return SUCCEEDED(r); };
        bool ok = step(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)), 1) &&
                  step(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev), 2) &&
                  step(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)), 3) &&
                  step(client->GetMixFormat(&fmt), 4) &&
                  step(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, fmt, nullptr), 5) &&
                  step(client->GetService(IID_PPV_ARGS(&cap)), 6) && step(client->Start(), 7);
        (void)hr;
        bool isFloat = fmt && (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
            (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && reinterpret_cast<WAVEFORMATEXTENSIBLE*>(fmt)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT));
        int channels = fmt ? fmt->nChannels : 2, bits = fmt ? fmt->wBitsPerSample : 32;
        float rate = fmt ? static_cast<float>(fmt->nSamplesPerSec) : 48000.f;
        std::vector<float> ring(N, 0.f);
        size_t head = 0;
        float peak = 0.05f;
        for (int tick = 1; ok && !m_stop; ++tick)
        {
            Sleep(20);
            if (tick % 100 == 0 && !IsDefaultDevice(en, dev)) break;   // about every 2 s: headphones swapped?
            UINT32 packet = 0;
            HRESULT next = S_OK;
            while (SUCCEEDED(next = cap->GetNextPacketSize(&packet)) && packet > 0)
            {
                ++m_packets;
                BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
                if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                for (UINT32 f = 0; f < frames; ++f)
                {
                    float s = 0;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data)
                    {
                        for (int c = 0; c < channels && c < 2; ++c)
                        {
                            if (isFloat && bits == 32) s += reinterpret_cast<float*>(data)[f * channels + c];
                            else if (bits == 16) s += reinterpret_cast<short*>(data)[f * channels + c] / 32768.f;
                        }
                        s /= static_cast<float>(std::min(2, channels));
                    }
                    float a = s < 0 ? -s : s;
                    if (a > m_maxSample) m_maxSample = a;
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) ++m_silent;
                    ring[head] = s;
                    head = (head + 1) % N;
                }
                cap->ReleaseBuffer(frames);
            }
            if (FAILED(next)) break;   // device unplugged
            Analyse(ring, head, rate, peak);
        }
        if (client) client->Stop();
        if (fmt) CoTaskMemFree(fmt);
        if (cap) cap->Release();
        if (client) client->Release();
        if (dev) dev->Release();
        if (en) en->Release();
    }

    static const size_t N = 1024;

    void Analyse(const std::vector<float>& ring, size_t head, float rate, float& peak)
    {
        // Hann window + radix-2 FFT
        static thread_local std::vector<float> re(N), im(N);
        for (size_t i = 0; i < N; ++i)
        {
            float w = 0.5f - 0.5f * std::cos(2 * 3.14159265f * i / (N - 1));
            re[i] = ring[(head + i) % N] * w; im[i] = 0;
        }
        for (size_t i = 1, j = 0; i < N; ++i)
        {
            size_t bit = N >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
        }
        for (size_t len = 2; len <= N; len <<= 1)
        {
            float ang = -2 * 3.14159265f / len;
            float wr = std::cos(ang), wi = std::sin(ang);
            for (size_t i = 0; i < N; i += len)
            {
                float cr = 1, ci = 0;
                for (size_t k = 0; k < len / 2; ++k)
                {
                    size_t a = i + k, b = i + k + len / 2;
                    float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                    float ncr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = ncr;
                }
            }
        }
        // 16 log-spaced bands from 40 Hz to 16 kHz
        float bands[16];
        float frame = 0;
        for (int b = 0; b < 16; ++b)
        {
            float f0 = 40.f * std::pow(400.f, b / 16.f), f1 = 40.f * std::pow(400.f, (b + 1) / 16.f);
            size_t k0 = static_cast<size_t>(f0 / rate * N), k1 = std::max(k0 + 1, static_cast<size_t>(f1 / rate * N));
            float sum = 0;
            for (size_t k = k0; k < k1 && k < N / 2; ++k) sum += std::sqrt(re[k] * re[k] + im[k] * im[k]);
            bands[b] = sum / (k1 - k0);
            frame = std::fmax(frame, bands[b]);
        }
        // Automatic gain: quiet music still moves, loud music doesn't clip.
        peak = std::fmax(frame, peak * 0.995f);
        peak = std::fmax(peak, 0.02f);
        std::lock_guard<std::mutex> g(m_mx);
        float level = 0;
        for (int b = 0; b < 16; ++b)
        {
            float v = std::fmin(1.f, bands[b] / peak);
            m_bands[b] = v > m_bands[b] ? v : m_bands[b] * 0.85f + v * 0.15f;   // fast attack, smooth release
            level += m_bands[b];
        }
        m_level = level / 16;
        m_bass = (m_bands[0] + m_bands[1] + m_bands[2]) / 3;
    }

    HANDLE m_thread = nullptr;
    std::atomic<bool> m_stop{ false };
    std::atomic<long> m_error{ 0 }, m_packets{ 0 };
    std::atomic<int> m_stage{ 0 };
    std::atomic<float> m_maxSample{ 0 };
    std::atomic<long> m_silent{ 0 };
    std::mutex m_mx;
    float m_bands[16] = {};
    float m_bass = 0, m_level = 0;
};

} // namespace scene
