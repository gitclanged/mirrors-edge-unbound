"""Offline end-to-end check. Run after tools/cards/build.bat. Examples contain synthetic numbers."""
import json
import math
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
examples = here / "examples-out"
exe = here.parents[1] / "build/cards/cards.exe"
ffmpeg = "ffmpeg.exe"
ffprobe = "ffprobe.exe"
titles = ["ORIGINAL", "FRAMERATE INDEPENDENCE + UNHOBBLEX", "UNBOUND"]
header = "at,game,steps,pieces\n"


def run(*args):
    return subprocess.check_output([str(a) for a in args])


def probe(path, width, height, frames):
    info = json.loads(run(ffprobe, "-v", "error", "-of", "json", "-show_streams", path))
    stream, = info["streams"]
    assert (stream["width"], stream["height"]) == (width, height)
    assert stream["codec_name"] == "h264" and stream["pix_fmt"] == "yuv420p"
    assert stream["avg_frame_rate"] == stream["r_frame_rate"] == "60/1"
    assert all(stream[key] == "bt709" for key in ("color_space", "color_transfer", "color_primaries"))
    assert int(stream["nb_frames"]) == frames
    assert math.isclose(float(stream["duration"]), frames/60, abs_tol=1e-6)
    data = path.read_bytes()
    assert 0 < data.index(b"moov") < data.index(b"mdat")
    print(f"{path.name}: {width}x{height}, {frames} frames, {frames/60:g} s, 60 fps, H.264 yuv420p BT.709 faststart")


def sample(video, picture, name):
    run(ffmpeg, "-v", "error", "-y", "-i", video, "-vf", f"select=eq(n\\,{picture})",
        "-frames:v", 1, "-update", 1, examples / name)


def flight(index, path):
    hz = 62 if index == 0 else 600
    with path.open("w") as f:
        f.write(header)
        if index == 2:
            f.write("1,7,1,0\n1.4,7.4,2,0\n1.6,0,3,0\n1.9,0.9,4,0\n")
        for i in range(5*hz + 1):
            game = 1 + i/hz
            extra = 0
            if index:
                extra = (i >= 762) * .016 + (i >= 2160) * .008
            if index == 1:
                extra += (i >= 884) * .031
            steps = int(i * 62/hz) if index == 1 else i
            pieces = i // 6 if index == 2 else -1
            f.write(f"{10 + game + extra},{game},{steps},{pieces}\n")


def first_picture(folder):
    # One-frame marker. The piece count reads 111 before 1.5, 222 at 1.5 and
    # 333 at the next 60 Hz picture. Compare the decoded field against a fixed 222.
    def decode(name, sequence):
        source, video = folder / (name + ".csv"), folder / (name + ".mp4")
        with source.open("w") as f:
            f.write(header)
            for i, game in enumerate([1, 1.49, 1.5, 1.51, 1.6]):
                f.write(f"{i/4},{game},{i},{sequence[i]}\n")
        run(exe, source, video, "title=TEST", "from=1.5", "to=1.6", "hold=0", "scale=1", f"ffmpeg={ffmpeg}")
        probe(video, 660, 366, 6)
        return run(ffmpeg, "-v", "error", "-i", video, "-vf", "crop=90:42:558:206",
                   "-pix_fmt", "gray", "-f", "rawvideo", "-")
    raw = decode("marker", [0, 111, 222, 333, 444])
    reference = decode("constant", [222]*5)
    size = 90*42
    def error(k):
        return sum(abs(a-b) for a, b in zip(raw[k*size:(k+1)*size], reference)) / size
    assert error(0) < 2 and error(1) > 8, (error(0), error(1))
    print(f"from=1.5 marker: picture 0 error {error(0):.2f}, picture 1 error {error(1):.2f} against 222")


def level_start(folder):
    # A menu, a load, 31 complete intervals at 62 Hz, then a torn final write.
    source = folder / "restart.csv"
    with source.open("w") as f:
        f.write(header + "1,3,1,0\n1.25,3.25,2,0\n2,0,3,0\n3,0.99,4,0\n")
        for i in range(32):
            f.write(f"{7 + i/62},{1 + i/62},{i+5},0\n")
        f.write("7.51,1.51,")
    video = folder / "restart.mp4"
    output = run(exe, source, video, "title=TEST", "from=1", "scale=1", "hold=0.25").decode()
    assert "62.000000 FPS" in output and "31 frames, 0.500000 s" in output, output
    probe(video, 660, 366, 31 + 15)


def test(folder):
    examples.mkdir(exist_ok=True)
    logs = []
    for i, title in enumerate(titles):
        name = ["original", "independence", "unbound"][i]
        source, video = folder / (name + ".csv"), folder / (name + ".mp4")
        flight(i, source)
        logs.append(f"{title}={source}")
        print(run(exe, source, video, "title=" + title, "from=1.5", "to=5.5").decode().strip())
        probe(video, 1320, 732, 720)
        sample(video, 66, name + ".png")
        if i == 2:
            sample(video, 240, "results.png")
    wide = folder / "comparison.mp4"
    print(run(exe, "results", wide, examples / "comparison.png", *logs, "from=1.5", "to=5.5",
              "note=Same flight, measured without recording").decode().strip())
    probe(wide, 2500, 776, 480)
    first_picture(folder)
    level_start(folder)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=exe.parent, prefix="card test ") as work:
        test(Path(work))
    print("Card tests passed")
