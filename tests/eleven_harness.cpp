#include "muse_eleven.h"
#include "eleven_stubs.h"
#include <cassert>
#include <string>
int main() {
    uint8_t output[16]{}; size_t n = 0;
    assert(!muse_eleven_begin("hello", 5));
    assert(!muse_eleven_configure("synthetic-key", "../invalid"));
    assert(!muse_eleven_configure("bad\nkey", "voice123"));
    assert(muse_eleven_configure("synthetic-key", "voice123"));
    std::string long_text(1024, 'a');
    assert(!muse_eleven_begin(long_text.c_str(), long_text.size()));
    const char *text = "hello \"friend\"\n";
    assert(muse_eleven_begin(text, strlen(text)));
    assert(fake_secure && fake_url == "https://api.elevenlabs.io/v1/text-to-speech/voice123?output_format=mp3_22050_32");
    assert(fake_key == "synthetic-key");
    assert(fake_body.find("\"model_id\":\"eleven_v4\"") != std::string::npos);
    assert(fake_timeout_ms == 10000);
    assert(fake_body.find("hello \\\"friend\\\"\\n") != std::string::npos);
    assert(muse_eleven_poll(output, sizeof(output), &n) == 1 && n == 4);
    fake_status = 401;
    assert(muse_eleven_begin("hello", 5));
    assert(muse_eleven_poll(output, sizeof(output), &n) == -1);
    fake_status = 200;
    assert(muse_eleven_begin("hello", 5));
    muse_eleven_cancel();
    assert(muse_eleven_poll(output, sizeof(output), &n) == -1);
    muse_eleven_clear();
    assert(!muse_eleven_begin("hello", 5));
}
