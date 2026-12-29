// Offline editor assets. Only this executable reads a recorded flight.
#include "results.h"

namespace {
using namespace panel;
using std::string;
struct Options {
    string ffmpeg = "ffmpeg.exe";
    string title, note = "same flight, measured without recording";
    double from = -1, to = -1, hold = 8;
    int scale = 2;
    std::vector<std::pair<string, string>> logs;
};

double Seconds(const string& value) {
    double n;
    auto end = value.data() + value.size();
    auto r = std::from_chars(value.data(), end, n);
    if (r.ec != std::errc{} || r.ptr != end || !std::isfinite(n) || n < 0)
        throw std::runtime_error("Invalid time or scale: " + value);
    return n;
}

Options Parse(int argc, char** argv, bool comparison) {
    Options opt;
    for (int i = comparison ? 4 : 3; i < argc; ++i) {
        string arg = argv[i];
        auto equal = arg.find('=');
        if (equal == string::npos || !equal) throw std::runtime_error("Expected name=value: " + arg);
        string key = arg.substr(0, equal), value = arg.substr(equal + 1);
        if (key == "note") {
            if (value.find_first_not_of(" \t") != string::npos) opt.note = value;
        } else if (key == "title" && !comparison) opt.title = value;
        else if (key == "from") opt.from = Seconds(value);
        else if (key == "to") opt.to = Seconds(value);
        else if (key == "hold" && !comparison) opt.hold = Seconds(value);
        else if (key == "ffmpeg") opt.ffmpeg = value;
        else if (key == "scale") {
            double scale = Seconds(value);
            if (scale < 1 || scale > 8 || scale != floor(scale)) throw std::runtime_error("Use an integer scale from 1 to 8");
            opt.scale = int(scale);
        } else if (comparison) opt.logs.emplace_back(key, value);
        else throw std::runtime_error("Unknown option " + key);
    }
    if (opt.from < 0 || (opt.to >= 0 && opt.to <= opt.from)) throw std::runtime_error("Specify from and a later optional to");
    if (comparison ? opt.logs.empty() : opt.title.empty()) throw std::runtime_error("Missing flight title or logs");
    return opt;
}

string Quote(const string& path) {
    if (path.empty() || path.find('"') != string::npos) throw std::runtime_error("Invalid file name");
    return "\"" + path + "\"";
}

// Feed raw, top-down GDI pixels to FFmpeg without invoking a shell. Only one copy of
// the static results frame crosses the pipe. FFmpeg repeats it for the specified hold.
class Encoder {
    HANDLE pipe = nullptr, process = nullptr;
    DWORD bytes;
public:
    Encoder(const Options& opt, int w, int h, const string& out, int repeats, const string& png = "") {
        bytes = w*h*4;
        string cmd = Quote(opt.ffmpeg) + " -hide_banner -loglevel error -y -f rawvideo -pixel_format bgr0 -video_size "
            + std::to_string(w) + "x" + std::to_string(h) + " -framerate 60 -i pipe:0 -map 0:v -vf "
              "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,"
              "setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709,"
              "tpad=stop_mode=clone:stop=" + std::to_string(repeats) +
              " -c:v libx264 -threads 6 -preset fast -crf 14 -pix_fmt yuv420p -color_range tv -colorspace bt709"
              " -color_primaries bt709 -color_trc bt709 -movflags +faststart " + Quote(out);
        if (!png.empty()) cmd += " -map 0:v -frames:v 1 -pix_fmt rgb24 -c:v png -update 1 " + Quote(png);
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE input;
        if (!CreatePipe(&input, &pipe, &sa, 0)) throw std::runtime_error("Cannot create encoder pipe");
        STARTUPINFOA si{sizeof si};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = input;
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        bool ok = SetHandleInformation(pipe, HANDLE_FLAG_INHERIT, 0)
            && CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
        CloseHandle(input);
        if (!ok) { CloseHandle(pipe); throw std::runtime_error("Cannot start " + opt.ffmpeg); }
        CloseHandle(pi.hThread);
        process = pi.hProcess;
    }
    void Send(const unsigned* pixels) {
        DWORD sent;
        if (!WriteFile(pipe, pixels, bytes, &sent, nullptr) || sent != bytes)
            throw std::runtime_error("FFmpeg stopped reading");
    }
    void Finish() {
        CloseHandle(pipe);
        pipe = nullptr;
        DWORD code;
        if (WaitForSingleObject(process, INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(process, &code) || code)
            throw std::runtime_error("FFmpeg failed");
    }
    ~Encoder() {
        if (pipe) CloseHandle(pipe);
        CloseHandle(process);
    }
};

void Report(const Result& r) {
    printf("%s: %.6f FPS, %.6f 1%% low, %.6f 0.1%% low, %.6f ms slowest, %zu frames, %.6f s\n",
           r.title.c_str(), r.fps, r.low, r.rare, r.slowest, r.frames, r.seconds);
}

void Card(const Options& opt, const string& path, const string& out) {
    auto rows = Load(path);
    bool throughEnd = opt.to < 0 || float(opt.to) > rows.back().game;
    double to = throughEnd ? rows.back().game : opt.to;
    auto result = Results(rows, opt.title, opt.from, to);
    Report(result);
    // Explicit edits are [from,to). Without a cut, include the last row's picture.
    double duration = (to - opt.from) * 60;
    if (duration >= INT_MAX-1 || opt.hold * 60 > INT_MAX) throw std::runtime_error("Video too long");
    int frames = std::max(1, int(ceil(duration - 1e-9)));
    // Test the boundary at the same float precision as the recorded level clock.
    if (throughEnd && float(opt.from + frames / 60.) <= rows.back().game) ++frames;
    int hold = int(std::round(opt.hold * 60));
    bool pieces = std::any_of(rows.begin(), rows.end(), [](auto& r) { return r.pieces >= 0; });
    Atlas atlas{};
    if (!atlas.Make(2560*opt.scale, 1440*opt.scale, false, opt.title.c_str(), false,
                    D3DFMT_X8R8G8B8, pieces, opt.note.c_str(), "2560 x 1440"))
        throw std::runtime_error("Cannot build panel or fit the title");
    auto& l = atlas.l;
    Canvas end(660, 366, opt.scale);
    end.End(result, opt.note);
    if (end.w != l.w || end.h != l.h) throw std::runtime_error("Inconsistent panel geometry");
    Encoder encoder(opt, l.w, l.h, out, std::max(0, hold - 1));
    Timeline timeline{rows};
    std::vector<unsigned> pixels(l.w*l.h);
    for (int k = 0; k < frames; ++k) {
        if (timeline.Advance(opt.from + k / 60.) || !k) {
            Numbers numbers;
            numbers.Format(timeline.reading);
            if (!pieces) numbers.value[Pieces][0] = 0;
            atlas.Compose(pixels.data(), l.w*4, 0, l.h, numbers, timeline.reading);
        }
        encoder.Send(pixels.data());
    }
    if (hold) encoder.Send(end.pixels);
    encoder.Finish();
    printf("%dx%d, 60 fps, %d flight + %d results pictures\n", l.w, l.h, frames, hold);
}

void Compare(const Options& opt, const string& out, const string& png) {
    std::vector<Result> results;
    for (auto& [title, path] : opt.logs) {
        auto rows = Load(path);
        results.push_back(Results(rows, title, opt.from, opt.to < 0 ? rows.back().game : opt.to));
        Report(results.back());
    }
    Canvas all(1250, 160 + (int)results.size()*76, opt.scale);
    all.Comparison(results, opt.note);
    Encoder encoder(opt, all.w, all.h, out, 8*60-1, png);
    encoder.Send(all.pixels);
    encoder.Finish();
    printf("%dx%d, 60 fps, 480 results pictures\n", all.w, all.h);
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 5) throw std::runtime_error(
            "cards <log.csv> <out.mp4> title=<text> from=<s> [to=<s>] [note=<text>] [scale=<n>] [hold=<s>] [ffmpeg=<path>]\n"
            "cards results <out.mp4> <out.png> <title>=<log.csv> ... from=<s> [to=<s>] [note=<text>]");
        bool comparison = !strcmp(argv[1], "results");
        auto opt = Parse(argc, argv, comparison);
        if (comparison) Compare(opt, argv[2], argv[3]);
        else Card(opt, argv[1], argv[2]);
        return 0;
    } catch (const std::exception& e) {
        fprintf(stderr, "cards: %s\n", e.what());
        return 1;
    }
}
