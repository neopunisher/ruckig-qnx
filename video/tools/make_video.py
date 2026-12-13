# /// script
# requires-python = ">=3.11"
# dependencies = ["pyte", "pillow"]
# ///
"""make_video.py - assemble the ruckig-qnx demo video from real recordings, generated cards and a synthetic
narration track (adapted from the first entry's pipeline).

usage: uv run video/tools/make_video.py --piper PIPER_BIN --voice en_US-joe-medium.onnx [--out video/out]

Inputs (see video/SCRIPT.md "Producing the cut"):
  video/footage/host_build.cast              scripts/build.sh on the Linux host with QNX SDP 8.0 (termcast.py)
  video/footage/qnx_{tests,rt,dev,hog}.cast  recorded in the QNX 8.0 guest over ssh (termcast.py)
  docs/img/{trajectory,compute,misses}.png   charts from results/demo (tools/plot_results.py)
Outputs: OUT/ruckig-qnx-demo.mp4 (1920x1080, H.264 + AAC), OUT/ruckig-qnx-demo.srt, OUT/build/*.
Without --piper the video is built with captions only (silent).
"""
from __future__ import annotations

import argparse
import re
import subprocess
import wave
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
W, H, FPS = 1920, 1080, 30
BG, FG, DIM = (13, 17, 23), (230, 237, 243), (139, 148, 158)
BLUE, ORANGE, GREEN, RED, MAG = (88, 166, 255), (240, 136, 62), (63, 185, 80), (248, 81, 73), (219, 97, 162)
DEJAVU = "/usr/share/fonts/truetype/dejavu/"
SUB_BAND = 130          # px kept free above the footer for burned-in captions
LEAD, TAIL = 0.5, 0.6   # silence before / after each section's narration (s)


def font(size: int, bold: bool = False, mono: bool = False) -> ImageFont.FreeTypeFont:
    name = ("DejaVuSansMono" if mono else "DejaVuSans") + ("-Bold" if bold else "")
    return ImageFont.truetype(DEJAVU + name + ".ttf", size)


# Captions are what the viewer reads; "say" is what the TTS voice is given.
def say(text: str) -> str:
    for a, b in [("QNX", "Q N X"), ("/dev/ruckig", "slash dev slash ruckig"), ("Ruckig", "Rookig"),
                 ("SCHED_FIFO", "sched fifo"), ("µs", " microseconds"), ("1 kHz", "one kilohertz"), ("SDP", "S D P"),
                 ("CPU", "C P U"), ("aarch64", "A arch sixty-four"), ("x86-64", "x eighty-six sixty-four"),
                 ("libc++", "lib C plus plus"), ("libsocket", "lib socket"), ("doctest", "doc test"),
                 ("CMake", "C make"), ("0.19.4", "zero point nineteen point four"), ("CI", "C I"), ("GCC", "G C C"),
                 ("LLVM", "L L V M"), ("QEMU", "kemu"), ("VM", "V M"), ("27,276", "twenty-seven thousand"),
                 ("60,000", "sixty thousand"), ("26 million", "twenty-six million")]:
        text = text.replace(a, b)
    return text


SECTIONS = [
    dict(id="title", visual=[("card", "title", 3.0)], text=""),
    dict(id="why", visual=[("card", "why", 0)],
         text="Ruckig is an open-source library for online robot motion. From any current position, velocity and "
              "acceleration, it computes a time-optimal, jerk-limited path to a new target in microseconds, so a "
              "controller can change its mind mid-motion. This project ports it to QNX 8.0."),
    dict(id="build", visual=[("cast", "host_build", "HOST · QNX SDP 8.0 CROSS-BUILD", "upstream v0.19.4 + patches/")],
         text="The port pins upstream release 0.19.4 and builds it with the QNX SDP toolchain for x86-64 and aarch64: "
              "CMake toolchain files and three small patches. Not a fork, and no change to the algorithm."),
    dict(id="porting", visual=[("card", "porting", 0)],
         text="On QNX, sockets live in libsocket. QNX pairs GCC with LLVM libc++, which fooled doctest. And a crash "
              "on a failed cloud request turned out to be an upstream bug, on Linux too."),
    dict(id="tests", visual=[("cast", "qnx_tests", "QNX 8.0 GUEST · LIVE", "upstream's test suite on QNX")],
         text="On a QNX 8.0 target in QEMU, upstream's own test suite runs five million random trajectories, as "
              "upstream CI does. Fifteen of fifteen test cases and 26 million assertions pass."),
    dict(id="rt", visual=[("cast", "qnx_rt", "QNX 8.0 GUEST · LIVE", "rt_ruckig: 1 kHz, SCHED_FIFO 60")],
         text="Now real time. A QNX timer pulse releases a 1 kHz loop at SCHED_FIFO priority sixty, pinned to one "
              "CPU. Each cycle calls Ruckig for a six-joint arm, and every two seconds the target jumps. Sampling "
              "takes under a microsecond, a full re-plan about twenty. Zero misses."),
    dict(id="compute", visual=[("card", "compute", 0)],
         text="In track mode the target moves every millisecond, so Ruckig re-plans all six joints every cycle. "
              "Over sixty thousand cycles: 10.7 µs on average, 47.8 at worst. Under five percent of the budget."),
    dict(id="dev", visual=[("cast", "qnx_dev", "QNX 8.0 GUEST · LIVE", "/dev/ruckig + shared memory")],
         text="The setpoint is published two ways. A tiny QNX resource manager, /dev/ruckig: cat it to read every "
              "joint, or echo a pose into it, and the arm re-plans on the next cycle. And lock-free shared memory, "
              "read here by a process that turns it into servo pulse widths."),
    dict(id="hog", visual=[("cast", "qnx_hog", "QNX 8.0 GUEST · LIVE", "a CPU hog on the same core")],
         text="What does QNX scheduling buy? Add a CPU hog at priority twenty on the same core. Below it, at "
              "priority ten, the loop loses forty-five percent of its cycles. At priority sixty: zero misses."),
    dict(id="results", visual=[("card", "misses", 0)],
         text="Over sixty-second runs, zero of 60,000 releases missed at priority sixty with the hog. The rare "
              "outliers left come from the VM's host, and we measure them from the host side."),
    dict(id="close", visual=[("card", "close", 0)],
         text="Patches, results and a draft upstream pull request are in the repository. Next: the aarch64 build on "
              "a Raspberry Pi 5, driving real servos. Ruckig on QNX. Thanks for watching."),
]


# ---------- cards ----------------------------------------------------------

def canvas(title: str | None = None) -> tuple[Image.Image, ImageDraw.ImageDraw]:
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    if title:
        d.text((96, 80), title, font=font(54, True), fill=FG)
        d.line([(96, 158), (W - 96, 158)], fill=(48, 54, 61), width=2)
    return img, d


def wrap(text: str, f: ImageFont.FreeTypeFont, width: int) -> list[str]:
    out, cur = [], ""
    for w in text.split():
        t = (cur + " " + w).strip()
        if f.getlength(t) <= width:
            cur = t
        else:
            out.append(cur)
            cur = w
    return out + ([cur] if cur else [])


def card_title() -> Image.Image:
    img, d = canvas()
    f = font(150, True)
    w1 = f.getlength("ruckig")
    x0 = (W - f.getlength("ruckig-qnx")) // 2
    d.text((x0, 330), "ruckig", font=f, fill=FG)
    d.text((x0 + w1, 330), "-qnx", font=f, fill=BLUE)
    d.text((W // 2, 590), "jerk-limited robot motion, re-planned every millisecond on QNX 8.0", font=font(52), fill=FG,
           anchor="mm")
    d.text((W // 2, 690), "a QNX 8.0 port of the open-source Ruckig library + a 1 kHz real-time demo",
           font=font(32), fill=DIM, anchor="mm")
    d.text((W // 2, 950), "QNX Global Hackathon 2026 · Open-Source Contribution & Ports", font=font(28), fill=DIM,
           anchor="mm")
    return img


def chart_card(title: str, png: str) -> Image.Image:
    img, d = canvas(title)
    ch = Image.open(ROOT / png).convert("RGB")
    avail_h = H - 190 - SUB_BAND - 30
    s = min((W - 160) / ch.width, avail_h / ch.height)
    ch = ch.resize((int(ch.width * s), int(ch.height * s)), Image.LANCZOS)
    img.paste(ch, ((W - ch.width) // 2, 180))
    return img


def card_why() -> Image.Image:
    return chart_card("Ruckig: online, jerk-limited trajectories (recorded on QNX)", "docs/img/trajectory.png")


def card_compute() -> Image.Image:
    return chart_card("Ruckig update() per 1 ms cycle on QNX 8.0", "docs/img/compute.png")


def card_misses() -> Image.Image:
    return chart_card("60 s runs at 1 kHz on QNX 8.0 (results/demo)", "docs/img/misses.png")


def card_porting() -> Image.Image:
    img, d = canvas("Porting Ruckig v0.19.4 to QNX 8.0")
    fb, f, fm = font(38, True), font(30), font(25, mono=True)
    cols = [
        (BLUE, "0001  libsocket", ["cloud client uses BSD sockets", "on QNX they live in libsocket,", "not libc: 16 undefined",
                                   "symbols → link socket on QNX"]),
        (ORANGE, "0002  GCC + libc++", ["QNX 8.0: GCC with LLVM libc++", "doctest checks libc++ only", "under clang → ambiguous",
                                        "std::ostream → std headers"]),
        (GREEN, "0003  upstream bug", ["failed cloud request →", "null json → type_error abort", "(on Linux too)",
                                       "→ return Result::Error"]),
    ]
    x = 96
    cw = (W - 2 * 96 - 2 * 40) // 3
    for col, head, items in cols:
        d.rounded_rectangle([x, 210, x + cw, 620], radius=18, outline=col, width=5)
        d.text((x + 30, 240), head, font=fb, fill=col)
        for k, it in enumerate(items):
            d.text((x + 30, 320 + k * 66), it, font=f, fill=FG)
        x += cw + 40
    d.text((96, 670), "Core algorithm: no source changes. Toolchain: cmake/qnx-{x86_64,aarch64le}.cmake", font=font(32, True),
           fill=FG)
    for k, ln in enumerate(["CMAKE_SYSTEM_NAME QNX · q++ -Vgcc_ntox86_64 / -Vgcc_ntoaarch64le · GCC 12.2 · sysroot $QNX_TARGET",
                            "upstream = git submodule pinned to v0.19.4 (a8db97a) · scripts/apply-patches.sh · not a fork"]):
        d.text((96, 730 + k * 46), ln, font=fm, fill=DIM)
    return img


def card_close() -> Image.Image:
    img, d = canvas()
    lines = [("ruckig-qnx", font(80, True), BLUE),
             ("scripts/build.sh && scripts/deploy.sh && rt_ruckig", font(36, mono=True), FG),
             ("Upstream tests on QNX 8.0: 15/15 cases, 26,250,188 assertions · 6-DOF re-plan every 1 ms: max 47.8 µs",
              font(30), DIM),
             ("Recorded in a QNX 8.0 guest under QEMU/KVM on a shared Linux host, not bare metal. aarch64le: cross-built.",
              font(28), DIM),
             ("Open source (MIT), upstream: github.com/pantor/ruckig. Link to this repo in the description.", font(28), DIM),
             ("Built for the QNX Global Hackathon 2026", font(32), FG)]
    y = 240
    for text, f, col in lines:
        for ln in wrap(text, f, W - 260):
            d.text((W // 2, y), ln, font=f, fill=col, anchor="mm")
            y += 62
        y += 28
    return img


CARDS = {"title": card_title, "why": card_why, "porting": card_porting, "compute": card_compute,
         "misses": card_misses, "close": card_close}


# ---------- media helpers ---------------------------------------------------

def run(cmd: list[str]) -> None:
    subprocess.run(cmd, check=True)


def duration(path: Path) -> float:
    out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(path)],
                         check=True, capture_output=True, text=True).stdout
    return float(out.strip())


def tts(piper: str, voice: str, text: str, out: Path) -> float:
    if not out.exists():
        subprocess.run([piper, "-m", voice, "--length-scale", "0.9", "-f", str(out)], input=say(text), text=True, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return duration(out)


def still(png: Path, secs: float, out: Path) -> None:
    run(["ffmpeg", "-y", "-loglevel", "error", "-loop", "1", "-framerate", str(FPS), "-i", str(png), "-t", f"{secs:.3f}",
         "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p", "-r", str(FPS), str(out)])


def fit(clip: Path, secs: float, out: Path) -> None:
    """Freeze the last frame so the clip lasts `secs`."""
    extra = max(0.0, secs - duration(clip))
    run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(clip), "-vf", f"tpad=stop_mode=clone:stop_duration={extra:.3f}",
         "-t", f"{secs:.3f}", "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p",
         "-r", str(FPS), str(out)])


def chunks(text: str) -> list[str]:
    """Caption chunks of at most ~2 lines."""
    out = []
    for sent in re.split(r"(?<=[.:;?!])\s+", text):
        while len(sent) > 110:
            cut = max(sent.rfind(", ", 0, 100), sent.rfind(" ", 0, 90))
            out.append(sent[:cut + 1].strip())
            sent = sent[cut + 1:].strip()
        if sent:
            out.append(sent)
    return out


def ts(t: float) -> str:
    ms = int(round(t * 1000))
    return f"{ms // 3600000:02d}:{ms // 60000 % 60:02d}:{ms // 1000 % 60:02d},{ms % 1000:03d}"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--piper", default="")
    ap.add_argument("--voice", default="")
    ap.add_argument("--out", default=str(ROOT / "video/out"))
    a = ap.parse_args()
    out = Path(a.out)
    b = out / "build"
    b.mkdir(parents=True, exist_ok=True)
    rate = 22050
    audio = bytearray()
    srt, n_sub, t = [], 0, 0.0
    parts: list[Path] = []
    for sec in SECTIONS:
        narr = 0.0
        wav = b / f"{sec['id']}.wav"
        if sec["text"] and a.piper:
            narr = tts(a.piper, a.voice, sec["text"], wav)
        elif sec["text"]:
            narr = len(sec["text"].split()) / 2.6   # ~156 words/min reading pace for captions
        # visuals: render casts first to learn their length
        vis = []
        for v in sec["visual"]:
            if v[0] == "cast":
                mp4 = b / f"{v[1]}.mp4"
                if not mp4.exists():
                    qnx = v[1].startswith("qnx_")
                    run(["uv", "run", str(ROOT / "video/tools/render_cast.py"), str(ROOT / f"video/footage/{v[1]}.cast"),
                         str(mp4), "--qnx" if qnx else "--host", "--banner", v[2], "--banner-sub", v[3],
                         "--subtitle-band", str(SUB_BAND), "--caption",
                         "Real output from the QNX 8.0 guest (QEMU/KVM, 2 vCPUs), recorded over ssh on Dec 13, 2026" if qnx
                         else "Linux host with QNX SDP 8.0: cross-building for the QNX target (Dec 13, 2026)"])
                vis.append(("clip", mp4, duration(mp4)))
            elif v[0] == "webm":
                mp4 = b / f"{v[1]}.mp4"
                if not mp4.exists():
                    run(["ffmpeg", "-y", "-loglevel", "error", "-ss", str(v[2]), "-i", str(ROOT / f"video/footage/{v[1]}.webm"),
                         "-vf", f"scale={W}:{H},fps={FPS}", "-c:v", "libx264", "-preset", "medium", "-crf", "18",
                         "-pix_fmt", "yuv420p", str(mp4)])
                vis.append(("clip", mp4, duration(mp4)))
            else:
                png = b / f"{v[1]}.png"
                CARDS[v[1]]().save(png)
                vis.append(("png", png, v[2]))
        fixed = sum(x[2] for x in vis if x[0] == "clip")
        total = max(LEAD + narr + TAIL, fixed + 1.5 * sum(1 for x in vis if x[0] == "png"),
                    max([x[2] for x in vis if x[0] == "png"] + [0]))
        free = total - fixed
        n_png = sum(1 for x in vis if x[0] == "png")
        for i, (kind, path, ln) in enumerate(vis):
            seg = b / f"{sec['id']}_{i}.mp4"
            if kind == "png":
                still(path, ln if ln and n_png == 1 and not sec["text"] else free / n_png, seg)
            else:
                last = i == len(vis) - 1
                fit(path, ln + (free if last and n_png == 0 else 0.0), seg)
            parts.append(seg)
        # narration audio, placed at t + LEAD
        start = int(round((t + LEAD) * rate)) * 2
        if a.piper and sec["text"]:
            with wave.open(str(wav)) as w:
                assert w.getframerate() == rate and w.getsampwidth() == 2 and w.getnchannels() == 1
                pcm = w.readframes(w.getnframes())
            end = start + len(pcm)
            if len(audio) < end:
                audio.extend(b"\0" * (end - len(audio)))
            audio[start:end] = pcm
        # captions spread over the narration by length
        if sec["text"]:
            cs = chunks(sec["text"])
            tot = sum(len(c) for c in cs)
            c0 = t + LEAD
            for c in cs:
                d = narr * len(c) / tot
                n_sub += 1
                srt.append(f"{n_sub}\n{ts(c0)} --> {ts(c0 + d - 0.05)}\n{c}\n")
                c0 += d
        t += total
    target = int(round(t * rate)) * 2
    audio.extend(b"\0" * max(0, target - len(audio)))
    with wave.open(str(b / "narration.wav"), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(bytes(audio[:target]))
    (b / "parts.txt").write_text("".join(f"file '{p.name}'\n" for p in parts))
    run(["ffmpeg", "-y", "-loglevel", "error", "-f", "concat", "-safe", "0", "-i", str(b / "parts.txt"), "-c", "copy",
         str(b / "silent.mp4")])
    srt_path = out / "ruckig-qnx-demo.srt"
    srt_path.write_text("\n".join(srt))
    style = ("FontName=DejaVu Sans,FontSize=13,PrimaryColour=&H00FFFFFF,OutlineColour=&H80000000,"
             "BackColour=&H99000000,BorderStyle=4,Outline=0,Shadow=0,MarginV=14,MarginL=60,MarginR=60")
    final = out / "ruckig-qnx-demo.mp4"
    aud = ["-i", str(b / "narration.wav")] if a.piper else []
    acodec = ["-c:a", "aac", "-b:a", "160k", "-shortest"] if a.piper else ["-an"]
    run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(b / "silent.mp4"), *aud,
         "-vf", f"subtitles={srt_path}:force_style='{style}'", "-c:v", "libx264", "-preset", "medium", "-crf", "18",
         "-pix_fmt", "yuv420p", *acodec, "-movflags", "+faststart", str(final)])
    print(f"{final}: {duration(final):.1f} s, {n_sub} captions")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
