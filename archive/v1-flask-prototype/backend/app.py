"""
CLIMAS Backend v2.0
Flask REST API for the CLIMAS indoor safety system.

Endpoints:
  Auth:
    POST /api/auth/register
    POST /api/auth/login
    GET  /api/auth/me

  Devices:
    POST /api/devices/register    ← called by firmware on WiFi connect
    POST /api/devices/pair        ← called by website when user enters 6-digit code
    GET  /api/devices             ← user's paired devices

  Readings:
    POST /api/readings            ← called by firmware every 30 s
    GET  /api/devices/<id>/readings

  Dashboard:
    GET  /api/dashboard           ← all devices + latest readings in one call

  Voice:
    GET  /api/voice/callback      ← Africa's Talking calls this when emergency call is answered
    POST /api/voice/callback

Deploy free in < 5 min:
  1. Push this file + requirements.txt to GitHub
  2. Create account on render.com
  3. New → Web Service → connect repo → Build=pip install -r requirements.txt → Start=python app.py
  4. Add Environment Variables (see .env.example)
"""

import os
import requests
from datetime import datetime, timedelta
from functools import wraps

from flask import Flask, request, jsonify, Response
from flask_sqlalchemy import SQLAlchemy
from flask_cors import CORS
from werkzeug.security import generate_password_hash, check_password_hash
from dotenv import load_dotenv

load_dotenv()

# ──────────────────────────────────────────────
#  APP SETUP
# ──────────────────────────────────────────────
app = Flask(__name__)
CORS(app, origins="*", supports_credentials=True)

app.config['SQLALCHEMY_DATABASE_URI'] = os.getenv(
    'DATABASE_URL', 'sqlite:///climas.db'
)
app.config['SQLALCHEMY_TRACK_MODIFICATIONS'] = False
app.config['JWT_SECRET'] = os.getenv('JWT_SECRET', 'change-this-before-deploying')

db = SQLAlchemy(app)


# ──────────────────────────────────────────────
#  MODELS
# ──────────────────────────────────────────────
class User(db.Model):
    id               = db.Column(db.Integer, primary_key=True)
    email            = db.Column(db.String(120), unique=True, nullable=False)
    password_hash    = db.Column(db.String(200), nullable=False)
    name             = db.Column(db.String(100), default='')
    emergency_phone  = db.Column(db.String(30), default='')  # +233...
    plan             = db.Column(db.String(20), default='free')  # free | basic | pro
    created_at       = db.Column(db.DateTime, default=datetime.utcnow)
    devices          = db.relationship('Device', backref='owner', lazy=True)

    def to_dict(self):
        return {'id': self.id, 'email': self.email,
                'name': self.name, 'plan': self.plan}


class Device(db.Model):
    id             = db.Column(db.Integer, primary_key=True)
    device_mac     = db.Column(db.String(30), unique=True, nullable=False)  # CLIMASA4F2C8
    device_secret  = db.Column(db.String(50), nullable=False)
    user_id        = db.Column(db.Integer, db.ForeignKey('user.id'), nullable=True)
    name           = db.Column(db.String(60), default='My CLIMAS')
    location       = db.Column(db.String(100), default='Ghana')
    pairing_code   = db.Column(db.String(10), nullable=True)  # null after pairing
    is_paired      = db.Column(db.Boolean, default=False)
    last_seen      = db.Column(db.DateTime, nullable=True)
    last_alert_at  = db.Column(db.DateTime, nullable=True)  # for call cooldown
    created_at     = db.Column(db.DateTime, default=datetime.utcnow)
    readings       = db.relationship('Reading', backref='device', lazy='dynamic',
                                     order_by='Reading.created_at.desc()')

    def to_dict(self):
        latest = self.readings.first()
        return {
            'id': self.id,
            'device_mac': self.device_mac,
            'name': self.name,
            'location': self.location,
            'is_paired': self.is_paired,
            'last_seen': self.last_seen.isoformat() if self.last_seen else None,
            'latest': latest.to_dict() if latest else None,
        }


class Reading(db.Model):
    id          = db.Column(db.Integer, primary_key=True)
    device_mac  = db.Column(db.String(30), db.ForeignKey('device.device_mac'), nullable=False)
    temp        = db.Column(db.Float)
    humidity    = db.Column(db.Float)
    gas_value   = db.Column(db.Integer)
    gas_alarm   = db.Column(db.Boolean, default=False)
    created_at  = db.Column(db.DateTime, default=datetime.utcnow)

    def to_dict(self):
        return {
            'temp': self.temp,
            'humidity': self.humidity,
            'gas_value': self.gas_value,
            'gas_alarm': self.gas_alarm,
            'created_at': self.created_at.isoformat(),
        }


# ──────────────────────────────────────────────
#  SIMPLE JWT (no dependency — just HMAC + base64)
# ──────────────────────────────────────────────
import hmac, hashlib, base64, json as _json, time

def _b64(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b'=').decode()

def _b64d(s: str) -> bytes:
    s += '=' * (-len(s) % 4)
    return base64.urlsafe_b64decode(s)

def create_token(user_id: int) -> str:
    header  = _b64(_json.dumps({'alg': 'HS256', 'typ': 'JWT'}).encode())
    payload = _b64(_json.dumps({'sub': user_id, 'iat': int(time.time()),
                                'exp': int(time.time()) + 30 * 86400}).encode())
    sig = _b64(hmac.new(
        app.config['JWT_SECRET'].encode(),
        f'{header}.{payload}'.encode(),
        hashlib.sha256
    ).digest())
    return f'{header}.{payload}.{sig}'

def decode_token(token: str):
    try:
        parts = token.split('.')
        if len(parts) != 3:
            return None
        header, payload, sig = parts
        expected = _b64(hmac.new(
            app.config['JWT_SECRET'].encode(),
            f'{header}.{payload}'.encode(),
            hashlib.sha256
        ).digest())
        if not hmac.compare_digest(sig, expected):
            return None
        data = _json.loads(_b64d(payload))
        if data.get('exp', 0) < time.time():
            return None
        return data
    except Exception:
        return None

def require_auth(f):
    """JWT auth decorator for user-facing endpoints."""
    @wraps(f)
    def decorated(*args, **kwargs):
        auth = request.headers.get('Authorization', '')
        token = auth.replace('Bearer ', '').strip()
        data = decode_token(token)
        if not data:
            return jsonify({'error': 'Unauthorized'}), 401
        user = User.query.get(data['sub'])
        if not user:
            return jsonify({'error': 'User not found'}), 401
        request.current_user = user
        return f(*args, **kwargs)
    return decorated

def verify_device():
    """Authenticate a firmware request by checking X-Device-Id + X-Device-Secret headers."""
    device_id     = request.headers.get('X-Device-Id', '')
    device_secret = request.headers.get('X-Device-Secret', '')
    if not device_id or not device_secret:
        return None
    return Device.query.filter_by(
        device_mac=device_id, device_secret=device_secret
    ).first()


# ──────────────────────────────────────────────
#  AUTH ENDPOINTS
# ──────────────────────────────────────────────
@app.route('/api/auth/register', methods=['POST'])
def register():
    data = request.get_json() or {}

    if not data.get('email') or not data.get('password'):
        return jsonify({'error': 'Email and password required'}), 400

    if User.query.filter_by(email=data['email'].lower()).first():
        return jsonify({'error': 'Email already registered'}), 409

    user = User(
        email=data['email'].lower().strip(),
        password_hash=generate_password_hash(data['password']),
        name=data.get('name', '').strip(),
        emergency_phone=data.get('emergency_phone', '').strip(),
    )
    db.session.add(user)
    db.session.commit()

    return jsonify({
        'token': create_token(user.id),
        'user': user.to_dict()
    }), 201


@app.route('/api/auth/login', methods=['POST'])
def login():
    data = request.get_json() or {}
    user = User.query.filter_by(email=(data.get('email', '')).lower()).first()

    if not user or not check_password_hash(user.password_hash, data.get('password', '')):
        return jsonify({'error': 'Invalid email or password'}), 401

    return jsonify({
        'token': create_token(user.id),
        'user': user.to_dict()
    })


@app.route('/api/auth/me', methods=['GET'])
@require_auth
def me():
    return jsonify(request.current_user.to_dict())


@app.route('/api/auth/me', methods=['PATCH'])
@require_auth
def update_me():
    """Update profile — name, emergency_phone, plan."""
    data = request.get_json() or {}
    user = request.current_user

    if 'name' in data:
        user.name = data['name'].strip()
    if 'emergency_phone' in data:
        user.emergency_phone = data['emergency_phone'].strip()
    if 'plan' in data and data['plan'] in ('free', 'basic', 'pro'):
        user.plan = data['plan']

    db.session.commit()
    return jsonify(user.to_dict())


# ──────────────────────────────────────────────
#  DEVICE — REGISTRATION (called by firmware)
# ──────────────────────────────────────────────
@app.route('/api/devices/register', methods=['POST'])
def device_register():
    """
    Firmware calls this every time it connects to WiFi.
    Creates device record if new, updates pairing code + location if existing.
    Response tells firmware whether it's been paired yet.
    """
    data = request.get_json() or {}

    device_id     = data.get('device_id', '').strip()
    device_secret = data.get('device_secret', '').strip()
    pairing_code  = data.get('pairing_code', '').strip()
    location      = data.get('location', 'Ghana').strip()

    if not device_id or not device_secret:
        return jsonify({'error': 'device_id and device_secret required'}), 400

    device = Device.query.filter_by(device_mac=device_id).first()

    if device:
        # Verify secret hasn't changed
        if device.device_secret != device_secret:
            return jsonify({'error': 'Secret mismatch — possible cloned device'}), 403
        # Refresh pairing code and location
        if not device.is_paired:
            device.pairing_code = pairing_code
        device.location   = location
        device.last_seen  = datetime.utcnow()
    else:
        device = Device(
            device_mac=device_id,
            device_secret=device_secret,
            pairing_code=pairing_code,
            location=location,
        )
        db.session.add(device)

    db.session.commit()

    return jsonify({
        'device_id': device_id,
        'paired':    device.is_paired,
        'user_id':   device.user_id,
    })


# ──────────────────────────────────────────────
#  DEVICE — PAIRING (called by website)
# ──────────────────────────────────────────────
@app.route('/api/devices/pair', methods=['POST'])
@require_auth
def pair_device():
    """
    User visits pair page after preorder, enters 6-digit code from OLED.
    This links the device to their account.
    """
    data = request.get_json() or {}
    code = data.get('pairing_code', '').strip()
    name = data.get('name', 'My CLIMAS').strip()

    if not code:
        return jsonify({'error': 'Pairing code required'}), 400

    device = Device.query.filter_by(pairing_code=code, is_paired=False).first()

    if not device:
        return jsonify({
            'error': 'Code not found or already used. '
                     'Make sure your device is powered on and connected to WiFi.'
        }), 404

    device.user_id     = request.current_user.id
    device.is_paired   = True
    device.name        = name
    device.pairing_code = None   # consume code — can't pair twice
    db.session.commit()

    return jsonify({
        'success': True,
        'device': device.to_dict()
    })


# ──────────────────────────────────────────────
#  DEVICE — LIST (website dashboard)
# ──────────────────────────────────────────────
@app.route('/api/devices', methods=['GET'])
@require_auth
def list_devices():
    devices = Device.query.filter_by(user_id=request.current_user.id).all()
    return jsonify([d.to_dict() for d in devices])


@app.route('/api/devices/<device_mac>', methods=['PATCH'])
@require_auth
def rename_device(device_mac):
    device = Device.query.filter_by(
        device_mac=device_mac, user_id=request.current_user.id
    ).first_or_404()

    data = request.get_json() or {}
    if 'name' in data:
        device.name = data['name'].strip()
    db.session.commit()
    return jsonify(device.to_dict())


# ──────────────────────────────────────────────
#  READINGS — PUSH (called by firmware every 30 s)
# ──────────────────────────────────────────────
@app.route('/api/readings', methods=['POST'])
def push_reading():
    """
    Firmware sends this.  Authenticated by X-Device-Id + X-Device-Secret headers.
    If alarm is active and user is on Basic/Pro plan, triggers emergency phone call.
    """
    device = verify_device()
    if not device:
        return jsonify({'error': 'Unauthorized — invalid device credentials'}), 401

    data = request.get_json() or {}

    reading = Reading(
        device_mac=device.device_mac,
        temp=data.get('temp'),
        humidity=data.get('humidity'),
        gas_value=data.get('gas'),
        gas_alarm=bool(data.get('alarm', False)),
    )
    db.session.add(reading)

    device.last_seen = datetime.utcnow()
    if data.get('location'):
        device.location = data['location']

    db.session.commit()

    # Keep only 500 most recent readings per device (prune older ones)
    count = Reading.query.filter_by(device_mac=device.device_mac).count()
    if count > 500:
        oldest = Reading.query.filter_by(device_mac=device.device_mac) \
                              .order_by(Reading.created_at.asc()) \
                              .limit(count - 500).all()
        for r in oldest:
            db.session.delete(r)
        db.session.commit()

    # Emergency call
    if reading.gas_alarm and device.is_paired and device.owner:
        if device.owner.plan in ('basic', 'pro'):
            _trigger_call(device)

    return jsonify({'received': True})


@app.route('/api/devices/<device_mac>/readings', methods=['GET'])
@require_auth
def get_readings(device_mac):
    device = Device.query.filter_by(
        device_mac=device_mac, user_id=request.current_user.id
    ).first_or_404()

    limit = min(int(request.args.get('limit', 48)), 500)
    rows  = device.readings.limit(limit).all()
    return jsonify([r.to_dict() for r in reversed(rows)])


# ──────────────────────────────────────────────
#  DASHBOARD — single call for all device data
# ──────────────────────────────────────────────
@app.route('/api/dashboard', methods=['GET'])
@require_auth
def dashboard():
    user = request.current_user
    devices = Device.query.filter_by(user_id=user.id).all()

    device_data = []
    for d in devices:
        rows = d.readings.limit(48).all()
        device_data.append({
            **d.to_dict(),
            'history': [r.to_dict() for r in reversed(rows)],
        })

    return jsonify({
        'user': user.to_dict(),
        'devices': device_data,
    })


# ──────────────────────────────────────────────
#  EMERGENCY CALL — Africa's Talking
# ──────────────────────────────────────────────
def _trigger_call(device: Device):
    """
    Initiate outbound voice call via Africa's Talking.
    5-minute cooldown prevents spam on sustained alarms.
    """
    if device.last_alert_at:
        elapsed = (datetime.utcnow() - device.last_alert_at).total_seconds()
        if elapsed < 300:   # 5-minute cooldown
            print(f'[CALL] Suppressed — cooldown {elapsed:.0f}s')
            return

    phone = device.owner.emergency_phone
    if not phone:
        print(f'[CALL] No emergency phone for user {device.owner.id}')
        return

    at_key      = os.getenv('AT_API_KEY', '')
    at_username = os.getenv('AT_USERNAME', 'sandbox')
    at_caller   = os.getenv('AT_CALLER_ID', '')    # your AT virtual number

    if not at_key or not at_caller:
        print(f'[CALL] Africa\'s Talking not configured — would call {phone}')
        return

    callback_url = os.getenv('APP_URL', 'http://localhost:5000') + '/api/voice/callback'
    callback_url += f'?device={device.name}'

    try:
        resp = requests.post(
            'https://voice.africastalking.com/call',
            headers={
                'apiKey': at_key,
                'Accept': 'application/json',
            },
            data={
                'username': at_username,
                'from':     at_caller,
                'to':       phone,
                'callActions': callback_url,
            },
            timeout=10
        )
        print(f'[CALL] Initiated → {phone} | Status: {resp.status_code}')
        device.last_alert_at = datetime.utcnow()
        db.session.commit()
    except Exception as e:
        print(f'[CALL] Failed: {e}')


@app.route('/api/voice/callback', methods=['GET', 'POST'])
def voice_callback():
    """
    Africa's Talking calls this URL when the recipient answers.
    We respond with XML that tells their TTS what to say.
    """
    device_name = request.args.get('device', 'your CLIMAS device')
    xml = f"""<?xml version="1.0" encoding="UTF-8"?>
<Response>
  <Say voice="en-US-Wavenet-D" playBeep="false">
    Urgent warning. {device_name} has detected dangerous gas levels.
    Please evacuate immediately and turn off your gas supply.
    This is an automated safety alert from CLIMAS.
  </Say>
  <Pause duration="1"/>
  <Say voice="en-US-Wavenet-D" playBeep="false">
    Danger. Gas leak detected. Evacuate immediately.
  </Say>
</Response>"""
    return Response(xml, mimetype='text/xml')


# ──────────────────────────────────────────────
#  HEALTH CHECK
# ──────────────────────────────────────────────
@app.route('/health', methods=['GET'])
def health():
    return jsonify({'status': 'ok', 'time': datetime.utcnow().isoformat()})


# ──────────────────────────────────────────────
#  MAIN
# ──────────────────────────────────────────────
if __name__ == '__main__':
    with app.app_context():
        db.create_all()
        print('[DB] Tables ready')

    port  = int(os.getenv('PORT', 5000))
    debug = os.getenv('FLASK_ENV', 'production') == 'development'
    print(f'[APP] Listening on port {port}')
    app.run(host='0.0.0.0', port=port, debug=debug)
