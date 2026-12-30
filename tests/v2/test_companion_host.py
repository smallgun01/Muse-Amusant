"""Task 10 host regressions of the ported lifecycle and ElevenLabs code (ports of the v1 host checks
tests/test_integration_playback.py and tests/test_elevenlabs.py, which stay unchanged).

The functions are extracted from the SDK cache while it is in the Beta state (patches 0007-0011
applied) and compiled with the host g++/cc. Skipped, not passed, when the cache is not in the
Beta state or no host compiler is on PATH.
Run: python -m unittest discover -s tests/v2 -p "test_*.py" -v
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MUSE = ROOT / ".cache" / "v2" / "sdk" / "esp32" / "components" / "muse"
SESSION = MUSE / "muse_chat_session.cpp"
VOICE = MUSE / "muse_voice.c"


def beta_state() -> bool:
    try:
        return "muse_hatch_turn_audio_active" in SESSION.read_text(encoding="utf-8") and \
               "reply_error_active" in VOICE.read_text(encoding="utf-8")
    except OSError:
        return False


def extract(source: str, marker: str) -> str:
    start = source.index(marker)
    opening = source.index("{", start)
    depth = 0
    for end in range(opening, len(source)):
        depth += (source[end] == "{") - (source[end] == "}")
        if depth == 0:
            return source[start:end + 1]
    raise AssertionError("unterminated function " + marker)


def run_cpp(testcase: unittest.TestCase, program: str, cxx: bool) -> None:
    compiler = shutil.which("g++" if cxx else "gcc") or shutil.which("c++" if cxx else "cc")
    if not compiler:
        testcase.skipTest("no host C/C++ compiler on PATH (NOT RUN)")
    with tempfile.TemporaryDirectory() as directory:
        src = Path(directory) / ("t.cpp" if cxx else "t.c")
        exe = Path(directory) / "t.exe"
        src.write_text(program, encoding="utf-8")
        std = "-std=c++17" if cxx else "-std=c11"
        subprocess.run([compiler, std, "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


@unittest.skipUnless(beta_state(), "SDK cache is not in the Beta state (NOT RUN)")
class LifecycleHostTests(unittest.TestCase):
    def test_audible_speech_versus_paced_silence(self):
        source = SESSION.read_text(encoding="utf-8")
        at = extract(source, 'extern "C" bool muse_hatch_turn_audio_active(size_t played)')
        pick = extract(source, "static int reply_message_at(size_t played)")
        voice = VOICE.read_text(encoding="utf-8")
        self.assertIn("muse_settings_speaker_on() && muse_hatch_turn_audio_active(played)", voice)
        program = r'''
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#define CONFIG_AMUSANT_COMPANION_LIFECYCLE 1
enum tts_t { TTS_NONE, TTS_QUEUED, TTS_ACTIVE, TTS_FINISHED };
struct msg_t { size_t len; int tts; uint32_t pcm_start, pcm_frames; };
struct turn_t { int nmsgs; msg_t msgs[8]; };
static turn_t s_turn{};
static std::atomic<bool> s_msg_audio[8];
''' + pick + "\n" + at + r'''
int main() {
    assert(!muse_hatch_turn_audio_active(0));
    s_turn.nmsgs = 2;
    s_turn.msgs[0] = {10, TTS_FINISHED, 0, 100};
    s_turn.msgs[1] = {10, TTS_ACTIVE, 100, 80};
    assert(!muse_hatch_turn_audio_active(0));          /* paced silence: not speaking */
    s_msg_audio[0].store(true);
    assert(muse_hatch_turn_audio_active(0));
    assert(muse_hatch_turn_audio_active(99));
    assert(!muse_hatch_turn_audio_active(100));        /* the next reply is still silent */
    s_msg_audio[1].store(true);
    assert(muse_hatch_turn_audio_active(100));
    assert(muse_hatch_turn_audio_active(179));
    assert(!muse_hatch_turn_audio_active(180));        /* past the message's frames */
    return 0;
}
'''
        run_cpp(self, program, cxx=True)

    def test_reply_error_is_visible_without_blocking_new_actions(self):
        source = VOICE.read_text(encoding="utf-8")
        active = extract(source, "static bool reply_error_active(void)")
        show = extract(source, "static void reply_error(const char *caption)")
        idle = extract(source, "static void go_idle(const char *caption)\n{")
        self.assertIn("error_age >= 1.5f", source)
        program = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#define CONFIG_AMUSANT_COMPANION_LIFECYCLE 1
enum { MUSE_MODE_IDLE, MUSE_MODE_LISTENING, MUSE_MODE_ERROR };
static int mode = MUSE_MODE_IDLE;
static float age;
static bool s_reply_error_shown;
static bool s_fail_caption = true;
static int muse_state_mode(float *p) { if (p) *p = age; return mode; }
static void muse_state_set_mode(int m) { mode = m; age = 0; }
static void set_mode(int m) { muse_state_set_mode(m); }
static void muse_state_set_caption(const char *format, ...) { (void)format; }
static void muse_state_poke(void) {}
static void muse_state_set_progress(float x) { (void)x; }
static void go_idle_for(const char *caption, unsigned hint_ms) {
    (void)hint_ms;
    muse_state_poke();
    muse_state_set_progress(0);
    set_mode(MUSE_MODE_IDLE);
    muse_state_set_caption("%s", caption);
    s_fail_caption = false;
}
static void go_idle(const char *caption);
''' + active + "\n" + show + "\n" + idle + r'''
int main(void) {
    reply_error("synthetic error");
    assert(mode == MUSE_MODE_ERROR && reply_error_active());
    go_idle("retry");                                   /* inside 1.5 s: the error face stays */
    assert(mode == MUSE_MODE_ERROR && s_fail_caption);
    muse_state_set_mode(MUSE_MODE_LISTENING);           /* a new press takes precedence */
    assert(!reply_error_active());
    go_idle("");
    assert(mode == MUSE_MODE_IDLE && !s_fail_caption);
    reply_error("synthetic error");
    age = 1.6f;                                         /* after 1.5 s idle may replace it */
    go_idle("");
    assert(mode == MUSE_MODE_IDLE && !reply_error_active());
    return 0;
}
'''
        run_cpp(self, program, cxx=False)


@unittest.skipUnless(beta_state(), "SDK cache is not in the Beta state (NOT RUN)")
class ElevenLabsHostTests(unittest.TestCase):
    def test_provider_client_with_the_v1_fake_transport(self):
        """tests/test_elevenlabs.py's fake-transport check, against the ported component (a copy of v1's)."""
        if not shutil.which("g++"):
            self.skipTest("no g++ on PATH (NOT RUN)")
        env = dict(os.environ, MUSE_ELEVEN_SOURCE=str(MUSE))
        r = subprocess.run([sys.executable, "-m", "unittest",
                            "tests.test_elevenlabs.ElevenLabsPatchTests.test_provider_client_with_fake_transport"],
                           cwd=ROOT, env=env, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn("skipped", r.stderr)


if __name__ == "__main__":
    unittest.main()
