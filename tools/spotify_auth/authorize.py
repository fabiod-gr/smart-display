import base64
import hashlib
import json
import secrets
import threading
import urllib.parse
import webbrowser

from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import requests

# ----------------------------------------
# SPOTIFY APP SETTINGS
# ----------------------------------------

CLIENT_ID = input("Enter Spotify Client ID: ").strip()

REDIRECT_URI = "http://127.0.0.1:8888/callback"
SCOPE = "user-read-currently-playing user-modify-playback-state"

AUTH_URL = "https://accounts.spotify.com/authorize"
TOKEN_URL = "https://accounts.spotify.com/api/token"

PLAYBACK_URL = (
    "https://api.spotify.com/v1/me/player/currently-playing"
)

# ----------------------------------------
# PKCE SECURITY
# ----------------------------------------

code_verifier = secrets.token_urlsafe(64)

code_challenge = base64.urlsafe_b64encode(
    hashlib.sha256(
        code_verifier.encode("ascii")
    ).digest()
).decode("ascii").rstrip("=")

state = secrets.token_urlsafe(24)

auth_result = {}
callback_received = threading.Event()

# ----------------------------------------
# LOCAL CALLBACK SERVER
# ----------------------------------------

class CallbackHandler(BaseHTTPRequestHandler):

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)

        if parsed.path != "/callback":
            self.send_error(404)
            return

        params = urllib.parse.parse_qs(parsed.query)

        auth_result["code"] = params.get("code", [None])[0]
        auth_result["state"] = params.get("state", [None])[0]
        auth_result["error"] = params.get("error", [None])[0]

        self.send_response(200)
        self.send_header(
            "Content-Type", "text/html; charset=utf-8"
        )
        self.end_headers()

        self.wfile.write(
            b"<h2>Authorization received.</h2>"
            b"<p>You can return to Python.</p>"
        )

        callback_received.set()

    def log_message(self, format, *args):
        pass


def main():

    if not CLIENT_ID:
        raise ValueError("Client ID cannot be empty.")

    server = HTTPServer(
        ("127.0.0.1", 8888), CallbackHandler
    )
    server.timeout = 1

    # Start browser authorization
    params = {
        "client_id": CLIENT_ID,
        "response_type": "code",
        "redirect_uri": REDIRECT_URI,
        "scope": SCOPE,
        "state": state,
        "code_challenge_method": "S256",
        "code_challenge": code_challenge
    }

    authorization_url = (
        AUTH_URL + "?" + urllib.parse.urlencode(params)
    )

    print("Opening Spotify authorization page...")
    webbrowser.open(authorization_url)

    try:
        # Accept callbacks for up to 120 seconds
        for _ in range(120):
            server.handle_request()

            if callback_received.is_set():
                break
    finally:
        server.server_close()

    if not callback_received.is_set():
        raise TimeoutError("Spotify authorization timed out.")

    if auth_result.get("error"):
        raise RuntimeError("Spotify authorization was denied.")

    if auth_result.get("state") != state:
        raise RuntimeError("OAuth state mismatch.")

    code = auth_result.get("code")

    if not code:
        raise RuntimeError("No authorization code received.")

    # ------------------------------------
    # EXCHANGE CODE FOR ACCESS TOKEN
    # ------------------------------------

    token_response = requests.post(
        TOKEN_URL,
        data={
            "grant_type": "authorization_code",
            "code": code,
            "redirect_uri": REDIRECT_URI,
            "client_id": CLIENT_ID,
            "code_verifier": code_verifier
        },
        timeout=15
    )

    if not token_response.ok:
        raise RuntimeError(
            f"Token request failed: "
            f"HTTP {token_response.status_code}"
        )

    tokens = token_response.json()
    access_token = tokens["access_token"]
    refresh_token = tokens.get("refresh_token")
    if not refresh_token:
        raise RuntimeError("Spotify did not return a refresh token.")

    token_file = Path(__file__).with_name("tokens.json")
    token_file.write_text(
        json.dumps({"refresh_token": refresh_token, "client_id": CLIENT_ID}, indent=2),
        encoding="utf-8"
    )
    print("Refresh token saved locally to tokens.json.")
    print("Spotify authorization successful!")

    # ------------------------------------
    # FETCH CURRENT SONG
    # ------------------------------------

    response = requests.get(
        PLAYBACK_URL,
        headers={
            "Authorization": f"Bearer {access_token}"
        },
        timeout=15
    )

    if response.status_code == 204:
        print("No current playback found.")
        print("Start a song in Spotify and run again.")
        return

    if response.status_code != 200:
        print("Playback request failed.")
        print("HTTP status:", response.status_code)
        if response.status_code == 429:
            print(
                "Retry-After:",
                response.headers.get("Retry-After")
            )
        return

    data = response.json()
    track = data.get("item")

    if not track or track.get("type") != "track":
        print("No supported music track is available.")
        return

    artists = ", ".join(
        artist["name"]
        for artist in track.get("artists", [])
    )

    album = track.get("album") or {}
    images = album.get("images") or []

    duration_ms = track.get("duration_ms") or 0
    progress_ms = data.get("progress_ms") or 0

    print("\n========== NOW PLAYING ==========")
    print("Song:", track.get("name", "Unknown"))
    print("Artist:", artists)
    print("Album:", album.get("name", "Unknown"))
    print("Playing:", data.get("is_playing", False))
    print("Progress:", progress_ms // 1000, "seconds")
    print("Duration:", duration_ms // 1000, "seconds")

    if images:
        print("Album artwork URL:", images[0]["url"])

    print("=================================")


if __name__ == "__main__":
    main()
