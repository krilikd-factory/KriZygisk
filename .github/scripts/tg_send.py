#!/usr/bin/env python3
"""Post the KriZygisk flashable zip to Telegram (a group, a forum topic, or a
private chat). Runs on the GitHub Actions runner, where the network is open — this
is how KriZygisk reaches Telegram, since the cloud build sandbox cannot.

A transient Telegram error warns; a permanent one (a bad or forbidden chat) fails the step,
so a misconfigured target is not mistaken for a delivery. Nothing is sent without a token.

usage: tg_send.py <zip> <version>
env:
  TG_TOKEN     bot token (required; from secrets.TELEGRAM_BOT_TOKEN)
  TG_CHAT      @group or numeric chat id (required)
  TG_TOPIC     forum topic id (optional; ignored by private chats)
  RELEASE_URL  GitHub release page (optional; shown as a button)
"""
import html
import json
import os
import subprocess
import sys
import time

CAP_LIMIT = 1024  # Telegram caption limit (visible characters)


def main():
    if len(sys.argv) < 3:
        print("usage: tg_send.py <zip> <version>")
        return 0
    zippath, ver = sys.argv[1], sys.argv[2]
    token = os.environ.get("TG_TOKEN", "").strip()
    chat = os.environ.get("TG_CHAT", "").strip()
    topic = os.environ.get("TG_TOPIC", "").strip()
    release_url = os.environ.get("RELEASE_URL", "").strip()

    if not token or not chat:
        print("TG: token or chat missing - nothing sent")
        return 0
    if not os.path.isfile(zippath):
        print("TG: zip not found:", zippath)
        return 0

    v = html.escape(ver)
    caption = (
        "\U0001F9EC <b>KriZygisk " + v + "</b>\n"
        "Zygisk \u043d\u0430 ptrace \u0434\u043b\u044f KernelSU \u0438 \u0444\u043e\u0440\u043a\u043e\u0432, APatch, Magisk.\n\n"
        "\u041f\u0440\u043e\u0448\u0438\u0442\u044c \u0432 root-\u043c\u0435\u043d\u0435\u0434\u0436\u0435\u0440\u0435 \u2192 \u043e\u0434\u0438\u043d \u0440\u0435\u0431\u0443\u0442."
    )
    if len(caption) > CAP_LIMIT:
        caption = caption[:CAP_LIMIT - 1] + "\u2026"

    cmd = [
        "curl", "-sS", "--max-time", "300",
        "--form-string", "chat_id=" + chat,
        "--form-string", "parse_mode=HTML",
        "--form-string", "caption=" + caption,
        "-F", "document=@" + zippath,
    ]
    if topic:
        cmd += ["--form-string", "message_thread_id=" + topic]
    if release_url:
        kb = json.dumps(
            {"inline_keyboard": [[{"text": "\U0001F680 \u0420\u0435\u043b\u0438\u0437 \u043d\u0430 GitHub", "url": release_url}]]},
            ensure_ascii=False, separators=(",", ":"),
        )
        cmd += ["--form-string", "reply_markup=" + kb]
    cmd += ["https://api.telegram.org/bot" + token + "/sendDocument"]

    # Send with retry: transient failures (empty/garbled body, 5xx, 429, network blip) are retried
    # with backoff; a clear client error (4xx other than 429) is final. Never fails the build.
    resp = {}
    desc = "error"
    delivered = False
    permanent = False
    for attempt in range(1, 5):
        try:
            out = subprocess.run(cmd, capture_output=True, text=True, timeout=360)
            resp = json.loads(out.stdout or "{}")
        except ValueError:
            resp = {}
            desc = "unreadable response: " + (out.stdout or out.stderr or "").strip()[:160]
        except Exception as e:  # noqa: BLE001 - network/timeout etc.; never fail the build
            resp = {}
            desc = "request error: " + str(e)
        else:
            if resp.get("ok"):
                delivered = True
                break
            desc = resp.get("description") or "error"
            code = resp.get("error_code")
            if isinstance(code, int) and 400 <= code < 500 and code != 429:
                permanent = True
                break  # permanent (bad chat / forbidden / bad request): do not retry
        if attempt < 4:
            wait = attempt * 3  # 3s, 6s, 9s
            try:
                wait = max(wait, int(resp.get("parameters", {}).get("retry_after", 0)))
            except Exception:  # noqa: BLE001
                pass
            print("TG: attempt %d failed (%s); retry in %ds" % (attempt, desc, wait))
            time.sleep(wait)

    if delivered:
        where = chat + (" (topic " + topic + ")" if topic else "")
        print("TG: delivered to", where)
        return 0
    # Not delivered. A permanent config error (a bad or forbidden chat, a bad request) is the
    # operator's to fix, so make it loud and fail this delivery step; a transient outage
    # (network / 5xx / 429 after retries) only warns, so a Telegram hiccup never fails a build.
    if permanent:
        print("::error::TG: not sent -", desc)
        return 1
    print("::warning::TG: not sent -", desc)
    return 0


if __name__ == "__main__":
    sys.exit(main())
