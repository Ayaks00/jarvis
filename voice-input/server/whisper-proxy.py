#!/usr/bin/env python3
"""
Локальный Whisper-прокси для голосового ввода (опционально).
Принимает POST с multipart-формой (поле `file`) и проксирует в OpenAI
Whisper API (или в любой другой endpoint, задаваемый через WHISPER_UPSTREAM).

Требования: только стандартная библиотека Python 3.8+.
Переменные окружения:
  OPENAI_API_KEY   — ключ OpenAI (если не задан, берётся из аргумента --api-key)
  WHISPER_UPSTREAM — полный URL, по умолчанию https://api.openai.com/v1/audio/transcriptions
  PORT             — порт, по умолчанию 9000

Запуск:
  python3 server/whisper-proxy.py --api-key sk-...
  # или
  OPENAI_API_KEY=sk-... python3 server/whisper-proxy.py

Демо подхватит его, если в настройках выбрать режим "Whisper" и указать
http://localhost:9000/v1/audio/transcriptions
"""
import argparse
import json
import os
import sys
import uuid
import urllib.request
import urllib.error
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

UPSTREAM_DEFAULT = "https://api.openai.com/v1/audio/transcriptions"
API_KEY = os.environ.get("OPENAI_API_KEY", "")
UPSTREAM = os.environ.get("WHISPER_UPSTREAM", UPSTREAM_DEFAULT)
PORT = int(os.environ.get("PORT", "9000"))


class Handler(BaseHTTPRequestHandler):
    server_version = "jarvis-whisper-proxy/1.0"

    def log_message(self, fmt, *args):
        sys.stderr.write("[proxy] " + (fmt % args) + "\n")

    def _cors(self):
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Authorization, Content-Type")

    def do_OPTIONS(self):
        self.send_response(204)
        self._cors()
        self.end_headers()

    def do_POST(self):
        key = API_KEY
        auth = self.headers.get("Authorization", "")
        if auth.startswith("Bearer "):
            key = auth[7:]
        if not key:
            return self._json(400, {"error": "no api key: set OPENAI_API_KEY or --api-key"})

        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        ctype = self.headers.get("Content-Type", "")

        boundary = None
        for part in ctype.split(";"):
            part = part.strip()
            if part.startswith("boundary="):
                boundary = part[len("boundary="):].strip('"')
        if not boundary:
            return self._json(400, {"error": "multipart boundary not found"})

        # Достаём поле file
        marker = f'--{boundary}'.encode()
        segments = body.split(marker)
        file_field = None
        for seg in segments:
            if b'filename=' in seg and b"Content-Type: audio" in seg:
                header_blob, _, file_data = seg.partition(b"\r\n\r\n")
                file_field = {
                    "name": "file",
                    "filename": "audio.webm",
                    "content_type": "audio/webm",
                    "data": file_data.rstrip(b"\r\n"),
                }
                break
        if file_field is None:
            return self._json(400, {"error": "no audio file in multipart body"})

        # Собираем multipart для upstream
        up_boundary = "----jarvis" + uuid.uuid4().hex
        parts = []
        parts.append(f"--{up_boundary}\r\nContent-Disposition: form-data; name=\"file\"; "
                     f"filename=\"{file_field['filename']}\"\r\n"
                     f"Content-Type: {file_field['content_type']}\r\n\r\n".encode())
        parts.append(file_field["data"])
        parts.append(b"\r\n")
        parts.append(f"--{up_boundary}\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nwhisper-1\r\n".encode())
        parts.append(f"--{up_boundary}\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n".encode())
        parts.append(f"--{up_boundary}--\r\n".encode())
        payload = b"".join(parts)

        req = urllib.request.Request(
            UPSTREAM,
            data=payload,
            method="POST",
            headers={
                "Authorization": f"Bearer {key}",
                "Content-Type": f"multipart/form-data; boundary={up_boundary}",
            },
        )
        try:
            with urllib.request.urlopen(req, timeout=120) as resp:
                data = resp.read().decode("utf-8", "replace")
                self.send_response(200)
                self._cors()
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.wfile.write(data.encode())
        except urllib.error.HTTPError as e:
            detail = e.read().decode("utf-8", "replace")[:500]
            self._json(e.code, {"error": f"upstream error {e.code}", "detail": detail})
        except Exception as e:  # noqa: BLE001
            self._json(502, {"error": str(e)})

    def _json(self, code, obj):
        data = json.dumps(obj).encode()
        self.send_response(code)
        self._cors()
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def main():
    global API_KEY, PORT
    ap = argparse.ArgumentParser()
    ap.add_argument("--api-key", default=None)
    ap.add_argument("--port", type=int, default=None)
    ap.add_argument("--upstream", default=None)
    args = ap.parse_args()

    if args.api_key:
        API_KEY = args.api_key
    if args.port:
        PORT = args.port
    if args.upstream:
        globals()["UPSTREAM"] = args.upstream

    if not API_KEY:
        print("Внимание: OPENAI_API_KEY не задан — запросы будут отклоняться.", file=sys.stderr)
    print(f"Whisper-прокси: http://localhost:{PORT}/v1/audio/transcriptions")
    print(f"Upstream: {UPSTREAM}")
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    main()
