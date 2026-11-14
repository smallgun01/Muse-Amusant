"""Exercise the patched playback-range selector with decoded and silent replies."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class PlaybackSelectionTests(unittest.TestCase):
    def test_decoded_audio_and_silent_fallback_ranges(self):
        sdk = Path(os.environ["MUSE_SDK"])
        source = (sdk / "esp32/components/muse/muse_chat_session.cpp").read_text(encoding="utf-8")
        marker = 'extern "C" bool muse_hatch_turn_audio_active(size_t played)'
        start = source.index(marker)
        opening = source.index("{", start)
        depth = 0
        for end in range(opening, len(source)):
            depth += (source[end] == "{") - (source[end] == "}")
            if depth == 0:
                break
        function = source[start:end + 1]
        voice = (sdk / "esp32/components/muse/muse_voice.c").read_text(encoding="utf-8")
        self.assertIn("muse_settings_speaker_on() && muse_hatch_turn_audio_active(played)", voice)
        program = r'''
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
enum { TTS_NONE, TTS_QUEUED, TTS_ACTIVE, TTS_FINISHED };
struct msg_t { int tts; uint32_t pcm_start, pcm_frames; };
struct turn_t { int nmsgs; msg_t msgs[8]; };
static turn_t s_turn{};
static std::atomic<bool> s_msg_audio[8];
''' + function + r'''
int main() {
    assert(!muse_hatch_turn_audio_active(0));
    s_turn.nmsgs=2;
    s_turn.msgs[0]={TTS_FINISHED,0,100};
    s_turn.msgs[1]={TTS_ACTIVE,100,80};
    assert(!muse_hatch_turn_audio_active(0)); // paced silence
    s_msg_audio[0].store(true);
    assert(muse_hatch_turn_audio_active(0));
    assert(muse_hatch_turn_audio_active(99));
    assert(!muse_hatch_turn_audio_active(100)); // next reply is silent
    s_msg_audio[1].store(true);
    assert(muse_hatch_turn_audio_active(100));
    assert(muse_hatch_turn_audio_active(179));
    assert(!muse_hatch_turn_audio_active(180));
}
'''
        compiler = shutil.which("g++")
        self.assertIsNotNone(compiler, "g++ is required for the playback host check")
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / "playback.cpp"
            exe = Path(directory) / "playback"
            src.write_text(program, encoding="utf-8")
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_reply_error_is_visible_without_blocking_new_actions(self):
        sdk = Path(os.environ["MUSE_SDK"])
        source = (sdk / "esp32/components/muse/muse_voice.c").read_text(encoding="utf-8")

        def extract(marker):
            start = source.index(marker)
            opening = source.index("{", start)
            depth = 0
            for end in range(opening, len(source)):
                depth += (source[end] == "{") - (source[end] == "}")
                if depth == 0:
                    return source[start:end + 1]
            self.fail("unterminated function")

        active = extract("static bool reply_error_active(void)")
        show = extract("static void reply_error(const char *caption)")
        idle = extract("static void go_idle(const char *caption)\n{")
        self.assertIn("error_age >= 1.5f", source)
        program = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#define CONFIG_MUSE_BOARD_M5STACK_STICKS3 1
enum { MUSE_MODE_IDLE, MUSE_MODE_LISTENING, MUSE_MODE_ERROR };
static int mode=MUSE_MODE_IDLE;
static float age;
static bool s_reply_error_shown;
static int muse_state_mode(float *p) { if (p) *p=age; return mode; }
static void muse_state_set_mode(int m) { mode=m; age=0; }
static void muse_state_set_caption(const char *format, ...) { (void)format; }
static void muse_state_poke(void) {}
static void muse_state_set_progress(float x) { (void)x; }
static void go_idle(const char *caption);
''' + active + "\n" + show + "\n" + idle + r'''
int main(void) {
    reply_error("synthetic error");
    assert(mode==MUSE_MODE_ERROR && reply_error_active());
    go_idle("retry");
    assert(mode==MUSE_MODE_ERROR);
    muse_state_set_mode(MUSE_MODE_LISTENING); // a new press takes precedence
    assert(!reply_error_active());
    go_idle("");
    assert(mode==MUSE_MODE_IDLE);
    reply_error("synthetic error");
    age=1.6f;
    go_idle("");
    assert(mode==MUSE_MODE_IDLE && !reply_error_active());
}
'''
        compiler = shutil.which("cc")
        self.assertIsNotNone(compiler, "a C compiler is required for the error-state host check")
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / "error.c"
            exe = Path(directory) / "error"
            src.write_text(program, encoding="utf-8")
            subprocess.run([compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
