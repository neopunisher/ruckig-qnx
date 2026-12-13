# ruckig-qnx demo video: script and how it was made

Output: `video/out/ruckig-qnx-demo.mp4` (1920x1080, H.264 + AAC, **2:41**; built locally, published on YouTube, not kept in git). Captions are burned in, and the same text
is in `video/out/ruckig-qnx-demo.srt`, which can be uploaded to YouTube as a caption track.

Everything on screen is real. The terminal output was recorded in the QNX 8.0 guest (QEMU/KVM) over ssh, plus the
cross-build on the Linux host. The charts are drawn from the per-cycle CSVs recorded on QNX (`results/demo`). The only
generated frames are the title, porting and closing cards.

There is no music. The narration is synthetic (piper TTS, voice `en_US-joe-medium`, released CC0). The video contains
no third-party logos or trademarks beyond naming QNX and the open-source Ruckig project.

## Shot list and narration

### title

*Visual:* card `title`

> (no narration)

### why

*Visual:* card `why`

> Ruckig is an open-source library for online robot motion. From any current position, velocity and acceleration, it computes a time-optimal, jerk-limited path to a new target in microseconds, so a controller can change its mind mid-motion. This project ports it to QNX 8.0.

### build

*Visual:* cast `host_build`

> The port pins upstream release 0.19.4 and builds it with the QNX SDP toolchain for x86-64 and aarch64: CMake toolchain files and three small patches. Not a fork, and no change to the algorithm.

### porting

*Visual:* card `porting`

> On QNX, sockets live in libsocket. QNX pairs GCC with LLVM libc++, which fooled doctest. And a crash on a failed cloud request turned out to be an upstream bug, on Linux too.

### tests

*Visual:* cast `qnx_tests`

> On a QNX 8.0 target in QEMU, upstream's own test suite runs five million random trajectories, as upstream CI does. Fifteen of fifteen test cases and 26 million assertions pass.

### rt

*Visual:* cast `qnx_rt`

> Now real time. A QNX timer pulse releases a 1 kHz loop at SCHED_FIFO priority sixty, pinned to one CPU. Each cycle calls Ruckig for a six-joint arm, and every two seconds the target jumps. Sampling takes under a microsecond, a full re-plan about twenty. Zero misses.

### compute

*Visual:* card `compute`

> In track mode the target moves every millisecond, so Ruckig re-plans all six joints every cycle. Over sixty thousand cycles: 10.7 µs on average, 47.8 at worst. Under five percent of the budget.

### dev

*Visual:* cast `qnx_dev`

> The setpoint is published two ways. A tiny QNX resource manager, /dev/ruckig: cat it to read every joint, or echo a pose into it, and the arm re-plans on the next cycle. And lock-free shared memory, read here by a process that turns it into servo pulse widths.

### hog

*Visual:* cast `qnx_hog`

> What does QNX scheduling buy? Add a CPU hog at priority twenty on the same core. Below it, at priority ten, the loop loses forty-five percent of its cycles. At priority sixty: zero misses.

### results

*Visual:* card `misses`

> Over sixty-second runs, zero of 60,000 releases missed at priority sixty with the hog. The rare outliers left come from the VM's host, and we measure them from the host side.

### close

*Visual:* card `close`

> Patches, results and a draft upstream pull request are in the repository. Next: the aarch64 build on a Raspberry Pi 5, driving real servos. Ruckig on QNX. Thanks for watching.

## Producing the cut

```sh
# 0. QNX target running (HEADLESS=1 docker/run-qemu.sh image/output) and scripts/deploy.sh done
P=$PWD/video/work/bin/qnxrun      # ssh into the guest, cd /data/ruckig, bin/ + lib/ on the paths
cat > video/work/bin/qnxrun <<'X'
#!/bin/sh
exec ssh -tt -q -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -p "${SSH_PORT:-2226}" root@127.0.0.1 \
  "cd /data/ruckig; export LD_LIBRARY_PATH=/data/ruckig/lib PATH=/data/ruckig/bin:\$PATH; $1"
X
chmod +x video/work/bin/qnxrun

# 1. Takes (termcast.py records a scripted terminal session as asciinema v2)
T=video/tools
uv run $T/termcast.py $T/scene_host_build.json video/footage/host_build.cast --prompt 'host:ruckig-qnx$ ' --cols 120 --cps 55
for s in tests dev hog; do
  uv run $T/termcast.py $T/scene_qnx_$s.json video/footage/qnx_$s.cast --prompt 'qnx:/data/ruckig# ' --cols 140 --rows 32 --cps 55 --exec-prefix "$P"
done
uv run $T/termcast.py $T/scene_qnx_rt.json video/footage/qnx_rt.cast --prompt 'qnx:/data/ruckig# ' --cols 152 --rows 32 --cps 55 --exec-prefix "$P"

# 2. Charts
uv run tools/plot_results.py results/demo --out docs/img

# 3. Cut: cards + casts rendered via pyte + piper narration + captions
printf '#!/bin/sh\nexec uvx --from piper-tts piper "$@"\n' > video/work/bin/piper; chmod +x video/work/bin/piper
uv run video/tools/make_video.py --piper $PWD/video/work/bin/piper --voice video/work/voice/en_US-joe-medium.onnx --out video/out
ffprobe -v error -show_entries format=duration -of csv=p=0 video/out/ruckig-qnx-demo.mp4    # must be < 180
```

The voice model is at https://huggingface.co/rhasspy/piper-voices, under `en/en_US/joe/medium`. Its MODEL_CARD gives the
licence as CC0. In the voice track "Ruckig" is spelled "Rookig" so the TTS says it roughly right. Without `--piper`, the build
produces a silent cut with captions only.
