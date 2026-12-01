from flask import Flask, request, jsonify, render_template_string, send_from_directory, Response
from pathlib import Path
from datetime import datetime
from zoneinfo import ZoneInfo
import sqlite3
import csv
import io
import os

BASE_DIR = Path(__file__).resolve().parent
DB_PATH = BASE_DIR / "sentinel.db"
IMAGE_DIR = BASE_DIR / "images"
IMAGE_DIR.mkdir(parents=True, exist_ok=True)

app = Flask(__name__)

API_KEY = os.getenv("SENTINEL_API_KEY", "change-me")

# Where the ESP32-CAM serves its live MJPEG stream. Override with, for example:
#   CAM_STREAM_URL=http://192.168.1.50:81/stream python app.py
# Set it to an empty string to hide the camera panel's feed.
CAM_STREAM_URL = os.getenv("CAM_STREAM_URL", "http://sentinel-cam.local:81/stream")
MAX_IMAGE_BYTES = 5 * 1024 * 1024

DASHBOARD_HTML = """
<!DOCTYPE html>
<html>
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Sentinel Home Defense</title>
    <style>
        body {
            font-family: Arial, sans-serif;
            margin: 24px;
            background: #f5f7fa;
            color: #172033;
        }
        h1 { color: #172033; }
        .cards {
            display: grid;
            grid-template-columns: repeat(3, 1fr);
            gap: 12px;
            margin: 20px 0;
        }
        .card {
            background: white;
            padding: 18px;
            border-radius: 12px;
            box-shadow: 0 2px 10px #0001;
        }
        .big {
            font-size: 28px;
            font-weight: bold;
            margin-top: 8px;
        }
        .table-container { overflow-x: auto; }
        table {
            width: 100%;
            border-collapse: collapse;
            background: white;
        }
        th, td {
            padding: 12px;
            border-bottom: 1px solid #ddd;
            text-align: left;
            font-size: 13px;
        }
        th { background: #e9edf3; }
        img {
            width: 110px;
            height: 80px;
            object-fit: cover;
        }
        .danger { color: #b00020; }
        .warning { color: #a15c00; }
        .info { color: #087f23; }
        tr.denied td { background: #fdeaea; }
        tr.granted td { background: #eaf7ee; }
        .live {
            background: white;
            padding: 12px;
            border-radius: 12px;
            box-shadow: 0 2px 10px #0001;
            max-width: 680px;
            margin-bottom: 24px;
        }
        #cam {
            width: 100%;
            height: auto;
            min-height: 120px;
            object-fit: contain;
            background: #000;
            border-radius: 8px;
            display: block;
        }
        .live-bar {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin-top: 8px;
            font-size: 13px;
        }
        @media(max-width: 700px) {
            .cards { grid-template-columns: repeat(2, 1fr); }
        }
    </style>
</head>

<body>
    <h1>Sentinel-Home-Defense</h1>
    <p>AI-Integrated IoT Home Security Monitoring System</p>

    <p><a href="/export.csv">Download Event Records (CSV)</a></p>

    <div class="cards">
        <div class="card">
            Total Events
            <div id="events" class="big">0</div>
        </div>
        <div class="card">
            Motion Events
            <div id="motion" class="big">0</div>
        </div>
        <div class="card">
            Sound Events
            <div id="sound" class="big">0</div>
        </div>
        <div class="card">
            Rain Events
            <div id="rain" class="big">0</div>
        </div>
        <div class="card">
            RFID Authorized
            <div id="granted" class="big info">0</div>
        </div>
        <div class="card">
            RFID Denied
            <div id="denied" class="big danger">0</div>
        </div>
    </div>

    <h2>Live Camera</h2>

    <div class="live">
        <img id="cam" alt="Live camera feed">
        <div class="live-bar">
            <span id="camStatus">Connecting...</span>
            <button onclick="reconnectCam()">Reconnect</button>
        </div>
    </div>

    <h2>Security Event History</h2>

    <div class="table-container">
        <table>
            <thead>
                <tr>
                    <th>Timestamp</th>
                    <th>Event</th>
                    <th>Severity</th>
                    <th>RFID UID</th>
                    <th>Motion</th>
                    <th>Sound</th>
                    <th>Rain</th>
                    <th>Message</th>
                    <th>Image</th>
                </tr>
            </thead>
            <tbody id="rows"></tbody>
        </table>
    </div>

<script>
function escapeHTML(value) {
    return String(value ?? '').replace(/[&<>"']/g, c => ({
        '&':'&amp;',
        '<':'&lt;',
        '>':'&gt;',
        '"':'&quot;',
        "'":'&#39;'
    }[c]));
}

async function refreshDashboard() {
    try {
        const response = await fetch('/api/events?limit=200');
        const data = await response.json();

        const statsResponse = await fetch('/api/stats');
        const stats = await statsResponse.json();

        document.getElementById('events').textContent = stats.total;
        document.getElementById('motion').textContent = stats.motion;
        document.getElementById('sound').textContent = stats.sound;
        document.getElementById('rain').textContent = stats.rain;
        document.getElementById('granted').textContent = stats.rfid_authorized;
        document.getElementById('denied').textContent = stats.rfid_denied;

        document.getElementById('rows').innerHTML = data.map(e => `
            <tr class="${e.event_type === 'rfid_denied' ? 'denied' : (e.event_type === 'rfid_authorized' ? 'granted' : '')}">
                <td>${escapeHTML(e.timestamp)}</td>
                <td>${escapeHTML(e.event_type)}</td>
                <td class="${escapeHTML(e.severity)}">
                    ${escapeHTML(e.severity)}
                </td>
                <td>${escapeHTML(e.rfid_uid)}</td>
                <td>${e.motion ? 'YES' : 'NO'}</td>
                <td>${e.sound ? 'YES' : 'NO'}</td>
                <td>${e.rain ? 'YES' : 'NO'}</td>
                <td>${escapeHTML(e.message)}</td>
                <td>
                    ${e.image_filename ?
                    `<a href="/images/${encodeURIComponent(e.image_filename)}"
                    target="_blank">View image</a>` : ''}
                </td>
            </tr>
        `).join('');
    } catch(error) {
        console.error("Dashboard update failed:", error);
    }
}

const CAM_STREAM_URL = {{ cam_stream|tojson }};
const camImg = document.getElementById('cam');
const camStatus = document.getElementById('camStatus');
let camRetry = null;

function reconnectCam() {
    clearTimeout(camRetry);
    if (!CAM_STREAM_URL) {
        camStatus.textContent = 'Camera not configured';
        return;
    }
    camStatus.textContent = 'Connecting...';
    // cache-buster so the browser opens a fresh stream connection
    camImg.src = CAM_STREAM_URL + (CAM_STREAM_URL.includes('?') ? '&' : '?') + 't=' + Date.now();
}

camImg.onload = () => { camStatus.textContent = 'Live'; };
camImg.onerror = () => {
    camStatus.textContent = 'Camera offline, retrying...';
    clearTimeout(camRetry);
    camRetry = setTimeout(reconnectCam, 5000);
};

reconnectCam();

refreshDashboard();
setInterval(refreshDashboard, 5000);
</script>

</body>
</html>
"""


def get_db():
    connection = sqlite3.connect(DB_PATH)
    connection.row_factory = sqlite3.Row
    return connection


def initialize_database():
    connection = get_db()

    connection.execute("""
        CREATE TABLE IF NOT EXISTS events (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            timestamp TEXT NOT NULL,
            device TEXT NOT NULL,
            event_type TEXT NOT NULL,
            severity TEXT NOT NULL,
            rfid_uid TEXT,
            motion INTEGER DEFAULT 0,
            sound INTEGER DEFAULT 0,
            rain INTEGER DEFAULT 0,
            message TEXT,
            image_filename TEXT
        )
    """)

    connection.commit()
    connection.close()


def authenticate():
    return request.headers.get("X-API-Key", "") == API_KEY


def current_time():
    return datetime.now(
        ZoneInfo("Asia/Kolkata")
    ).isoformat(timespec="seconds")


@app.route("/")
def dashboard():
    return render_template_string(DASHBOARD_HTML, cam_stream=CAM_STREAM_URL)


@app.route("/api/health")
def health():
    return jsonify({
        "status": "online",
        "server": "Sentinel Home Defense",
        "time": current_time()
    })


@app.route("/api/events", methods=["POST"])
def create_event():

    if not authenticate():
        return jsonify({"error": "Unauthorized"}), 401

    data = request.get_json(silent=True) or {}

    event_type = str(data.get("event_type", "unknown"))[:64]
    severity = str(data.get("severity", "info"))[:16]
    device = str(data.get("device", "unknown"))[:64]
    rfid_uid = str(data.get("rfid_uid", ""))[:64]
    message = str(data.get("message", ""))[:255]

    motion = int(bool(data.get("motion", False)))
    sound = int(bool(data.get("sound", False)))
    rain = int(bool(data.get("rain", False)))

    connection = get_db()

    cursor = connection.execute("""
        INSERT INTO events (
            timestamp, device, event_type, severity,
            rfid_uid, motion, sound, rain, message
        )
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
    """, (
        current_time(), device, event_type, severity,
        rfid_uid, motion, sound, rain, message
    ))

    event_id = cursor.lastrowid

    connection.commit()
    connection.close()

    return jsonify({
        "success": True,
        "event_id": event_id
    })


@app.route("/api/events/<int:event_id>/image", methods=["POST"])
def upload_image(event_id):

    if not authenticate():
        return jsonify({"error": "Unauthorized"}), 401

    image_data = request.get_data(cache=False)

    if not image_data:
        return jsonify({"error": "Empty image"}), 400

    if len(image_data) > MAX_IMAGE_BYTES:
        return jsonify({"error": "Image too large"}), 413

    if request.content_type != "image/jpeg":
        return jsonify({"error": "JPEG required"}), 415

    if not image_data.startswith(b"\xff\xd8\xff"):
        return jsonify({"error": "Invalid JPEG"}), 400

    filename = f"event_{event_id}_{datetime.now().strftime('%Y%m%d_%H%M%S')}.jpg"

    image_path = IMAGE_DIR / filename
    image_path.write_bytes(image_data)

    connection = get_db()

    cursor = connection.execute(
        "UPDATE events SET image_filename=? WHERE id=?",
        (filename, event_id)
    )

    connection.commit()
    connection.close()

    if cursor.rowcount == 0:
        image_path.unlink(missing_ok=True)
        return jsonify({"error": "Event not found"}), 404

    return jsonify({
        "success": True,
        "filename": filename
    })


@app.route("/images/<path:filename>")
def view_image(filename):
    return send_from_directory(IMAGE_DIR, filename)


@app.route("/api/events")
def get_events():

    limit = request.args.get("limit", 100, type=int)
    limit = max(1, min(limit, 500))

    connection = get_db()

    records = connection.execute("""
        SELECT * FROM events
        ORDER BY id DESC
        LIMIT ?
    """, (limit,)).fetchall()

    connection.close()

    return jsonify([dict(record) for record in records])


@app.route("/api/stats")
def get_stats():

    connection = get_db()

    row = connection.execute("""
        SELECT
            COUNT(*) AS total,
            COALESCE(SUM(event_type = 'motion'), 0) AS motion,
            COALESCE(SUM(event_type = 'sound'), 0) AS sound,
            COALESCE(SUM(event_type IN ('rain_start', 'rain_stop')), 0) AS rain,
            COALESCE(SUM(event_type = 'rfid_authorized'), 0) AS rfid_authorized,
            COALESCE(SUM(event_type = 'rfid_denied'), 0) AS rfid_denied
        FROM events
    """).fetchone()

    connection.close()

    return jsonify(dict(row))


@app.route("/export.csv")
def export_csv():

    connection = get_db()

    records = connection.execute("""
        SELECT * FROM events
        ORDER BY id DESC
    """).fetchall()

    connection.close()

    output = io.StringIO()
    writer = csv.writer(output)

    writer.writerow([
        "ID", "Timestamp", "Device", "Event",
        "Severity", "RFID UID", "Motion",
        "Sound", "Rain", "Message", "Image"
    ])

    for record in records:
        writer.writerow(list(record))

    return Response(
        output.getvalue(),
        mimetype="text/csv",
        headers={
            "Content-Disposition":
            "attachment; filename=sentinel_events.csv"
        }
    )


initialize_database()


if __name__ == "__main__":
    app.run(
        host="0.0.0.0",
        port=5001,
        debug=False
    )
