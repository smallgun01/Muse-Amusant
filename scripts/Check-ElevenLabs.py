"""Check ElevenLabs with one synthetic phrase and print only safe status data."""

import getpass
import json
import re
import sys
import urllib.error
import urllib.request


VOICE_ID_RE = re.compile(r"[A-Za-z0-9_-]{1,64}")
SAFE_ERROR_CODES = {
    "authorization_error",
    "authentication_error",
    "bad_request",
    "concurrent_limit_exceeded",
    "feature_not_available",
    "insufficient_credits",
    "internal_error",
    "invalid_api_key",
    "invalid_audio_format",
    "invalid_content_type",
    "invalid_output_format",
    "invalid_parameters",
    "invalid_voice_id",
    "invalid_voice_settings",
    "malformed_json",
    "max_character_limit_exceeded",
    "missing_api_key",
    "missing_required_field",
    "model_access_denied",
    "not_found",
    "payment_required",
    "quota_exceeded",
    "rate_limit_error",
    "rate_limit_exceeded",
    "request_too_large",
    "service_unavailable",
    "sign_in_required",
    "unauthorized",
    "unsupported_model",
    "validation_error",
    "voice_not_found",
}

TEST_TEXT = "Hello from a short local TTS check."
MAX_AUDIO_BYTES = 96 * 1024


def safe_error_code(body):
    """Return only a whitelisted provider code; never expose its message."""
    try:
        parsed = json.loads(body.decode("utf-8"))
        detail = parsed.get("detail", {})
        if isinstance(detail, dict):
            for field in ("code", "status", "type"):
                value = detail.get(field)
                if isinstance(value, str) and value in SAFE_ERROR_CODES:
                    return value
    except (UnicodeDecodeError, json.JSONDecodeError, AttributeError):
        pass
    return "provider_rejected"


def main():
    if not sys.stdin.isatty() or not sys.stdout.isatty():
        raise SystemExit("Run interactively in a private terminal.")

    voice_id = input("ElevenLabs voice ID: ").strip()
    if not VOICE_ID_RE.fullmatch(voice_id):
        raise SystemExit("Invalid voice ID.")

    api_key = getpass.getpass("ElevenLabs API key (hidden): ")
    if not api_key:
        raise SystemExit("API key is required.")

    url = (
        "https://api.elevenlabs.io/v1/text-to-speech/"
        + voice_id
        + "?output_format=mp3_22050_32"
    )
    payload = json.dumps(
        {"text": TEST_TEXT, "model_id": "eleven_v4"},
        ensure_ascii=False,
        separators=(",", ":"),
    ).encode("utf-8")
    request = urllib.request.Request(
        url,
        data=payload,
        headers={
            "Accept": "audio/mpeg",
            "Content-Type": "application/json",
            "xi-api-key": api_key,
        },
        method="POST",
    )
    del api_key

    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            audio = response.read(MAX_AUDIO_BYTES + 1)
            if response.status != 200:
                print("Unexpected HTTP status; no response body was displayed.")
                return
            if not audio:
                print("HTTP 200 but no audio bytes were returned.")
                return
            if len(audio) > MAX_AUDIO_BYTES:
                print("Audio exceeded the local diagnostic size bound.")
                return
            print(f"Provider request succeeded: HTTP 200, audio_bytes={len(audio)}.")
            print("The audio was kept in memory only and was not saved or played.")
    except urllib.error.HTTPError as error:
        try:
            body = error.read(4096)
        finally:
            error.close()
        code = safe_error_code(body)
        print(f"Provider rejected the synthetic request: HTTP {error.code}, code={code}.")
    except (urllib.error.URLError, TimeoutError, OSError):
        print("No HTTP response; check local network/TLS and retry.")
    finally:
        payload = b""
        request.data = None
        request.headers.pop("Xi-api-key", None)
        url = ""


if __name__ == "__main__":
    main()
