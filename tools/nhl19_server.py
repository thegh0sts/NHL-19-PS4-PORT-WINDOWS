#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""NHL 19 online server for playing with a friend (run by the player who hosts).

The UFC 3 server (tools/ufc3_server.py: redirector, Nucleus, Blaze login and game sessions) with
NHL 19's answers where the two games differ. NHL 19 runs Blaze SDK 15.1.1.7.1 and DirtySDK
15.1.4.0.1; its preAuth reply carries a QoS config in the newer layout (QosConfigInfo: QCNF the QoS
coordinator, LTPS the ping sites, CQRR/CQFR/SQRR the refresh rates), not UFC 3's BWPS/LNP/LTPS.
The tags come from the game's own TDF reflection (tools/ufc3_tdf_schema.py on a BB_NET_TRAP_DUMP).

    python3 tools/nhl19_server.py [--qos coordinator|none] [--ports ...]

--qos coordinator (default): QCNF points the game at a QoS coordinator on this server
    (qoscoordinator.ea.com, TCP COORDINATOR_PORT). The game speaks gRPC over HTTP/2 there
    (/eadp.qoscoordinator.QOSCoordinator/ClientCall), most likely inside TLS; for now the port only
    logs what arrives, to learn the exchange.
--qos none: no QCNF at all, only ping sites and refresh rates, in case the game then measures QoS
    the older way (UDP ping sites, which the UFC 3 server already answers) instead.

Status: development. Get past the QoS step, then the Blaze login (the same tags as UFC 3's).
"""
import argparse
import asyncio
import itertools
import time
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ufc3_auth  # noqa: E402
import ufc3_games  # noqa: E402
import ufc3_server as base  # noqa: E402
from blaze_tdf import INT, STRING, BLOB, STRUCT, LIST, MAP, OBJID, OBJTYPE, VARIABLE, NOTIFICATION, Struct, encode_struct  # noqa: E402

SERVICE = 'nhl-2019-ps4'
CLIENT_ID, SERVER_ID = 'NHL2019_PS4_CLIENT', 'NHL2019_PS4_SERVER'
COORDINATOR_HOST = 'qoscoordinator.ea.com'  # *.ea.com resolves to this server in the port
COORDINATOR_PORT = 10745
QOS_MODE = 'coordinator'

# The Nucleus client ids the game is told to use (and the identity store accepts).
ufc3_auth.CLIENT_ID, ufc3_auth.SERVER_ID = CLIENT_ID, SERVER_ID
base.CLIENT_CONFIG.update({
    'consoleClientId': CLIENT_ID,
    # The game reads four Blaze config keys for its Nucleus login (eboot getters 0x25e2d10..0x25e2d70):
    # nucleusConnect, nucleusProxy, consoleClientId and identityRedirectUri. Without the last one
    # its /connect/auth carries no redirect_uri. The value is the identity library's own callback
    # address (eboot string next to "Nucleus::IdentitySessionImpl::TaskPool").
    'identityRedirectUri': 'https://nucleus/oauth_callback',
    # The game's login state machine (eboot 0x2fe4418, state 6 at 0x2fe469d), once the EA login is
    # done, reads this key from the Blaze config and asks EA for an auth code for that client id,
    # which the Blaze login then carries. Without it the machine goes to its error state (16) with
    # no message: the login stopped after /connect/tokeninfo.
    'blazeServerClientId': SERVER_ID,
    # Dynamic messages (NHL_DYNAMIC_MSG, eboot 0x2fda894..0x2fdacee): the home screen's message
    # tiles come from EA's "aruba" service at UNIFIED_MESSAGING_URL; this server answers /aruba/
    # with no messages. Without the keys no request was ever made.
    'UNIFIED_MESSAGING_URL': 'https://accounts.ea.com/aruba/',
    'UNIFIED_MESSAGING_PROJECT_ID': 'nhl19',
    'UNIFIED_MESSAGING_CLIENT_ID': CLIENT_ID,
    'UNIFIED_MESSAGING_ENV': 'prod',
    # The home screen's featured tiles (job nhl-job:online-config:featured-tiles:list:get, eboot
    # 0x16a7f90) read these through nhl-data:online-config:info:get (0x1167f20), which looks them
    # up in this Blaze config; a missing key fails the job ("Internal error.") and the home screen
    # stays empty. Values are tile ids (strtol base 10); which id is which tile is in the game's UI
    # data, so these are a first guess (override with NHL19_TILES=a,b,c,d).
    **{f'MAIN_HUB_FEATURED_TILE_{n + 1}': v for n, v in
       enumerate((os.environ.get('NHL19_TILES') or '1,2,3,4').split(',')[:4])},
    # Ads (NHL_DYNAMIC_ADS, 0x2fd8b6a..0x2fd91fd): off.
    'UNIFIED_MESSAGING_ADS_ENABLED': 'false',
    'UNIFIED_MESSAGING_ADS_TIMEOUT': '5',
    'UNIFIED_MESSAGING_ADS_TIMER': '60',
    # PIN telemetry (eboot 0x25cc37d): host, port (strtol base 10) and environment. Without them the
    # game opens a TCP connection to an empty host name right after Blaze connects. Port 443 reaches
    # this server (40443), which accepts the posts below.
    'PIN_SERVER_ADDRESS': 'pin-river.data.ea.com',
    'PIN_SERVER_PORT': '443',
    'PIN_SERVER_ENV': 'prod',
    'easo_sku': 'NHL2019_PS4',
    'gameface_sku': 'NHL2019',
    # fetchClientConfig 'NHL_CTS_CONNECTION' (asked right after preAuth): the keys the eboot reads
    # next to that name. Without them the game opens a TCP connection to an empty host name
    # ("resolve  -> refused") and the online login stops after Nucleus tokeninfo. XMSHD is EA's
    # content service (next to NHL_ROSTER in the eboot); this server answers /xmshd/search.
    'CTS_XMSHD_BASE_URL': 'https://accounts.ea.com/xmshd',
    'CTS_XMSHD_ENVIRONMENT': 'prod',
    'CTS_SKU': 'NHL2019_PS4',
    'CTS_AUTH_SERVER': 'https://accounts.ea.com',
    # A found match (eboot 0x2550450): how it measures the connection. It keeps SPAN * 1000 / FREQUENCY
    # samples: without the frequency both games crashed, dividing by 0 (0x2551d57). EA's values are not
    # known; these are ours (ping in ms).
    'NETWORK_LATENCY_RECENT_STATS_SPAN_SECONDS': '10',
    'NETWORK_STATISTIC_COLLECTION_MS_FREQUENCY': '1000',
    'NETWORK_STATISTIC_MAX_POSSIBLE_PING': '999',
    'NETWORK_STATISTIC_GREEN_PING_TIMES': '60',
    'NETWORK_STATISTIC_YELLOW_PING_TIMES': '120',
    # The fewest players per game type, "type:flag-a,b;c,d~e;f|type:..." (parsed at 0x25527a6): a players
    # in all and c on each side; b and d are the same for the other kind of session (0x254c640). The flag
    # and e, f are 0 as the game has them itself. The host starts a found match only if its type is listed
    # (0x258b5f5): with an empty text both games stayed on "Finding opponent". 23 is Online Versus casual
    # (onlinegametype in online_playnow_casual_h2h.json), and comes first; the others get the same rule,
    # as this server only makes matches of two.
    'ONLINEGAMETYPE_MINIMUMUSER_GAMEREQUIREMENTS': '|'.join(
        f'{kind}:0-2,2;1,1~0;0' for kind in (23, *(k for k in range(1, 64) if k != 23))),
})


# The controls help ("onboarding") per online mode, read while a found match is set up
# (nhl:system:gameplay:setup, eboot 0x16bbc50): "1" is on, anything else off. A missing key is an error
# there, which the game shows as "Failed to retrieve data" for configure-game.
ONBOARDING_MODES = '''
    VERSUS_COMPETITIVE VERSUS_CASUAL VERSUS_UNRANKED SHOOTOUT_COMPETITIVE SHOOTOUT_UNRANKED OTP HUT
    EASHL_SEASON EASHL_SEASON_3S EASHL_PLAYOFF EASHL_PLAYOFF_3S EASHL_CHALLENGE EASHL_DROP_IN
    EASHL_DROP_IN_3S EASHL_DROP_IN_GM3ON3 EASHL_COMPETITIVE_SEASONS GM3ON3_TIMEDPERIODS GM3ON3_RACEGOALS
    GM3ON3_UNRANKED GM3ON3_CAMPAIGNCOOP RESORT_GAUNTLET RESORT_PROAM RESORT_PROAM_SOLO
'''.split()
base.CLIENT_CONFIG.update({f'ONBOARDING_SETTINGS_ENABLED_{mode}': '0' for mode in ONBOARDING_MODES})
base.CLIENT_CONFIG['ONBOARDING_SETTINGS_MAX_DIV_EASHL'] = '0'


def seconds(n):
    """TDF TimeValue: microseconds."""
    return n * 1_000_000


def qos_config(host_ip: str):
    """Blaze::QosConfigInfo as NHL 19's reflection has it (out/nhl19-tdf-schema.txt):
    CQFR clientQosFailureRefreshRate, CQRR clientQosRefreshRate, LTPS pingSiteInfoByAliasMap
    (alias -> QosPingSiteInfo PSA address, PSP port), QCNF qosCoordinatorInfo (QosCoordinatorInfo:
    DPSP defaultPingSitesPort, QCA address, QCP port, QPR profile), SQRR serverQosRefreshRate."""
    # The three times go as INT: TIME is not a wire type the game reads (see the census below). Sent as
    # TIME they cost the game this whole config, so it never measured its ping. The library
    # sends no match request before the first measurement has succeeded (eboot 0x34cdb28); the private
    # sessions' patches (patches/NHL19-Private.xml) take that check out.
    site = Struct(PSA=(STRING, host_ip), PSP=(INT, base.QOS_PORT))
    fields = Struct(
        CQFR=(INT, seconds(60)),
        CQRR=(INT, seconds(300)),
        LTPS=(MAP, (STRING, STRUCT, [('local', site)])),
        SQRR=(INT, seconds(300)),
    )
    if QOS_MODE == 'coordinator':
        fields['QCNF'] = (STRUCT, Struct(DPSP=(INT, base.QOS_PORT), QCA=(STRING, COORDINATOR_HOST),
                                         QCP=(INT, COORDINATOR_PORT), QPR=(STRING, SERVICE)))
    return fields


def preauth_reply(request, host_ip: str = '127.0.0.1') -> bytes:
    """Blaze::Util::PreAuthResponse (NHL 19 reflection): ASRC, CIDS, CLID, CONF, ESRC, INST, MAID,
    MINR, NASP, PILD, PLAT, QOSS, RSRC, SVER."""
    return encode_struct([
        ('ASRC', STRING, '303107'),
        ('CIDS', LIST, (INT, base.OFFERED)),
        ('CLID', STRING, SERVER_ID),  # the server's Nucleus client id (2nd /connect/auth)
        ('CONF', STRUCT, Struct(CONF=(MAP, (STRING, STRING, sorted(base.CLIENT_CONFIG.items()))))),
        ('ESRC', STRING, '303107'),
        ('INST', STRING, SERVICE),
        ('MINR', INT, 0),
        ('NASP', STRING, 'cem_ea_id'),
        ('PILD', STRING, ''),
        ('PLAT', STRING, 'ps4'),
        ('QOSS', STRUCT, qos_config(host_ip)),
        ('RSRC', STRING, '303107'),
        ('SVER', STRING, 'Blaze 15.1.1.7.1 (NHL 19 native port server)'),
    ])


base.preauth_reply = preauth_reply  # ufc3_server.blaze looks it up at call time


_ufc3_nucleus_answer = base.nucleus_answer


def _png(size, rgb):
    import struct
    import zlib
    row = b'\0' + bytes(rgb) * size
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(row * size)) + chunk(b'IEND', b''))


AVATAR_PNG = _png(240, (0x1f, 0x3a, 0x5f))  # 240x240, PSN's large avatar size


def nucleus_answer(request: bytes) -> bytes:
    """UFC 3's Nucleus answers, plus what NHL 19's identity library (the eboot's TokenInfoGet)
    reads from /connect/tokeninfo: client_id, scope, expires_in, pid_id, pid_type, user_id,
    device_id, persona_id (xbox_prv on Xbox only), any missing one being "Failed to parse response
    Json for field". The game asks for the device id with an X-Include-Deviceid header."""
    import json
    head, _, _ = request.partition(b'\r\n\r\n')
    line = head.split(b'\r\n', 1)[0].decode('latin-1')
    path = line.split(' ')[1].split('?', 1)[0] if ' ' in line else ''
    asked = [h.decode('latin-1').strip() for h in head.split(b'\r\n')[1:] if h.lower().startswith(b'x-include-')]
    if asked:
        print(f'{base.stamp()} nucleus: {path} asks {", ".join(asked)}', flush=True)
    # Which part of the game made the request: Blaze's console login adds 'display' and its own
    # parameters; the game's identity library sends release_type / guest_mode / ps4_env. Codes,
    # tickets and tokens are not printed.
    import urllib.parse
    target = line.split(' ')[1] if ' ' in line else ''
    body = request.partition(b'\r\n\r\n')[2].decode('utf-8', 'replace')
    params = urllib.parse.parse_qsl(urllib.parse.urlsplit(target).query) + urllib.parse.parse_qsl(body)
    if params and path.startswith('/connect/'):
        secret = ('code', 'access_token', 'refresh_token', 'client_secret', 'ps4_ticket', 'token', 'nonce')
        shown = [f'{k}={"<hidden>" if k in secret else v[:60]}' for k, v in params]
        print(f'{base.stamp()} nucleus: {path} parameters: {"; ".join(shown)}', flush=True)
    if path == '/nv2/auth':
        # SportsLoginService::Login: POST {CTS_AUTH_SERVER}/nv2/auth (UFC 3 used /easo/auth/nv2/auth);
        # LoginHandler reads the same EASW-* response headers as UFC 3's.
        from email.parser import BytesHeaderParser
        headers = BytesHeaderParser().parsebytes(head.partition(b'\r\n')[2] + b'\r\n\r\n')
        print(f'{base.stamp()} easo: sports login for {headers.get("X-UFC3-Online-Id", "Player")}', flush=True)
        return base.easo_login_answer(headers)
    if path == '/xmshd/search':
        # Content search (CMS SearchFileHandler, "%ssearch"): during each online check the game
        # looks for its store config (File_Type ps4_dimecfg_na; at boot it has no
        # /temp0/commerce/dimecfg_na.xml). The answer is an EA::Online::CMS::SearchContentResult,
        # whose reflected members (eboot 0x282ca20) are "count" and "files" (a list of
        # ContentSummary); UFC 3's "results" is not read. A 503 here may be why Online Versus
        # gives up and logs out: answer "no files" instead (XMSHD_MODE=offline keeps the 503).
        body = request.partition(b'\r\n\r\n')[2]
        print(f'{base.stamp()} xmshd: search {" ".join(body.decode("utf-8", "replace").split())}', flush=True)
        if os.environ.get('XMSHD_MODE') == 'offline':
            return b'HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n'
        return base.json_answer('200 OK', {'count': 0, 'files': []})
    if path.startswith('/aruba'):
        # Dynamic messages (UNIFIED_MESSAGING_URL): the game's parser (eboot 0x2fdc340) looks up
        # "triggers", then per entry "triggerid", "actions" and "attributes"; UFC 3's
        # {"messages": []} has no "triggers". No messages: an empty list.
        body = request.partition(b'\r\n\r\n')[2]
        print(f'{base.stamp()} aruba: {path} asks {body[:400].decode("utf-8", "replace")}', flush=True)
        # The home screen asks for trigger "HOME" and builds its tiles from the answer's actions:
        # an empty list (or none) left it with no tiles. Offline the request fails and the game
        # uses its built-in tiles, so fail it the same way (ARUBA_MODE=empty keeps the old answer).
        if os.environ.get('ARUBA_MODE') == 'empty':
            try:
                asked = json.loads(body or b'{}').get('triggerids') or []
            except ValueError:
                asked = []
            return base.json_answer('200 OK', {'triggers': [{'triggerid': str(t), 'actions': []} for t in asked]})
        return b'HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n'
    if path.startswith('/psn-avatar/'):
        # The PSN profiles the runtime makes up point their avatarUrls here (Online Versus
        # downloads the player's avatar): one plain picture for everybody.
        print(f'{base.stamp()} avatar: {path}', flush=True)
        return (b'HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %d\r\n'
                b'Connection: close\r\n\r\n' % len(AVATAR_PNG)) + AVATAR_PNG
    if path in ('/pinEvents', '/bugsentry/session/', '/bugsentry/session'):
        # Telemetry and crash-session posts: accepted and dropped.
        return base.json_answer('200 OK', {'status': 'ok'})
    answer = _ufc3_nucleus_answer(request)
    if path == '/connect/token' and answer.startswith(b'HTTP/1.1 200'):
        # The identity library's TokenGetByCode reads access_token, token_type, refresh_token and
        # id_token (eboot strings next to "TokenGetByCode"); UFC 3's answer has no refresh_token.
        import secrets
        body = json.loads(answer.partition(b'\r\n\r\n')[2])
        body.setdefault('refresh_token', 'rt-' + secrets.token_hex(16))
        body.setdefault('refresh_token_expires_in', 2592000)
        print(f'{base.stamp()} nucleus: token fields {sorted(body)}', flush=True)
        return base.json_answer('200 OK', body)
    if path != '/connect/tokeninfo' or not answer.startswith(b'HTTP/1.1 200'):
        return answer
    body = json.loads(answer.partition(b'\r\n\r\n')[2])
    body.setdefault('device_id', f'ps4-{body.get("pid_id", "0")}')
    print(f'{base.stamp()} nucleus: tokeninfo fields {sorted(body)}', flush=True)
    return base.json_answer('200 OK', body)


base.nucleus_answer = nucleus_answer  # ufc3_server.handle looks it up at call time


async def coordinator(reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
    """QoS coordinator port: for now logs what the game sends (a TLS ClientHello, or HTTP/2 in the
    clear: 'PRI * HTTP/2.0'), then closes, so the game soon counts its measurement as failed."""
    peer = writer.get_extra_info('peername')
    print(f'{base.stamp()} qos coordinator: client {peer[0]}:{peer[1]}', flush=True)
    try:
        total = 0
        while total < 65536:
            data = await asyncio.wait_for(reader.read(4096), timeout=10 if total == 0 else 1)
            if not data:
                break
            what = base.describe(data) if total == 0 else 'more'
            if data.startswith(b'PRI * HTTP/2.0'):
                what = 'HTTP/2 without TLS (connection preface)'
            print(f'{base.stamp()} qos coordinator: {len(data)} B, {what}: {data[:96].hex(" ")}', flush=True)
            total += len(data)
    except (asyncio.TimeoutError, ConnectionError):
        pass
    finally:
        await base.close_writer(writer)
    print(f'{base.stamp()} qos coordinator: client {peer[0]}:{peer[1]} closed', flush=True)


# Stats (component 7). The Online Versus screen asks getStatGroup (4) for "VersusSummary" and then
# getStatsByGroupAsync (0x10): its reply is empty and the values come afterwards as the Stats
# notification GetStatsAsyncNotification (0x32, in the eboot's notification table at 0x348c0d0),
# a KeyScopedStatValues. Without it the screen waited forever. No stats are kept yet: every group
# has the columns below, all 0.
STATS = 0x7
GET_STAT_GROUP, GET_STATS_BY_GROUP_ASYNC, GET_STATS_ASYNC_NOTIFICATION = 0x4, 0x10, 0x32
USER_ENTITY = (0x7802, 1)
_pending_notes = []
# The stat columns the game's summary jobs read (OnlinePlaynowSummary, eboot 0x1148e00: StatsList of
# EntityId, DNF, Wins, Losses, OvertimeLosses, Mmr). With no columns in the group, the Online
# Versus hub ran nhl-data:online:stats:online-playnow-summary:list:get and then cancelled,
# left and logged out. Every player has 0 in each until results are stored.
STAT_COLUMNS = ('DNF', 'Wins', 'Losses', 'OvertimeLosses', 'Mmr')


def _request_value(request, tag, default=None):
    item = request.get(tag) if hasattr(request, 'get') else None
    return item[1] if item else default


def stat_group(request) -> bytes:
    name = _request_value(request, 'NAME', '') or ''
    return encode_struct([
        ('CNAM', STRING, name), ('DESC', STRING, ''), ('ETYP', OBJTYPE, USER_ENTITY),
        ('KSUM', MAP, (STRING, STRING, [])), ('META', STRING, ''), ('NAME', STRING, name),
        ('STAT', LIST, (STRUCT, [
            [('CATG', STRING, name), ('DFLT', STRING, '0'), ('DRVD', INT, 0), ('FRMT', STRING, '%d'),
             ('KIND', STRING, ''), ('LDSC', STRING, column), ('META', STRING, ''), ('NAME', STRING, column),
             ('SDSC', STRING, column), ('TYPE', INT, 0)]
            for column in STAT_COLUMNS])),
    ])


def stats_by_group_async(request) -> bytes:
    name = _request_value(request, 'NAME', '') or ''
    view = _request_value(request, 'VID', 0) or 0
    entities = list((_request_value(request, 'EID', (INT, [])) or (INT, []))[1])
    values = encode_struct([
        ('GRNM', STRING, name), ('KEY', STRING, ''), ('LAST', INT, 1),
        ('STS', STRUCT, [('STAT', LIST, (STRUCT, [
            [('EID', INT, e), ('ETYP', OBJTYPE, USER_ENTITY), ('POFF', INT, 0),
             ('STAT', LIST, (STRING, ['0'] * len(STAT_COLUMNS)))]
            for e in entities]))]),
        ('VID', INT, view),
    ])
    for e in entities:
        writer = base.CONNECTIONS.get(e)
        if writer is not None:
            _pending_notes.append((writer, base.Frame(STATS, GET_STATS_ASYNC_NOTIFICATION, 0, NOTIFICATION, values)))
    print(f'{base.stamp()} stats: {name} for {entities} (view {view}): all {len(STAT_COLUMNS)} stats 0', flush=True)
    return b''


_ufc3_send_game_notes = base.send_game_notes


def _send_notes(notes):
    # The Blaze loop calls this right after each reply: the stats notification goes out after the
    # reply to getStatsByGroupAsync, as the client expects.
    while _pending_notes:
        writer, note = _pending_notes.pop(0)
        try:
            writer.write(note.encode())
        except ConnectionError:
            writer.close()
        else:
            print(f'{base.stamp()} blaze: -> {note}', flush=True)
    _ufc3_send_game_notes(notes)


base.send_game_notes = _send_notes
base.HANDLERS[(STATS, GET_STAT_GROUP)] = stat_group
base.HANDLERS[(STATS, GET_STATS_BY_GROUP_ASYNC)] = stats_by_group_async

# Stats Central asks for the list of leaderboards (0x11, by folder: "Versus"), which would come later as a
# notification; after an empty reply its loading screen stayed for good. There are none here: an error, which
# the game shows with a way back (seen with Recent Games).
GET_LEADERBOARD_TREE_ASYNC = 0x11


def no_leaderboards(request) -> bytes:
    raise base.Refused(f'no leaderboards here (Stats Central, "{_request_value(request, "NAME", "")}")')


base.HANDLERS[(STATS, GET_LEADERBOARD_TREE_ASYNC)] = no_leaderboards


# ThirdPartyOptIn (component 0x86c): the "Connect with the NHL" screen of the first sign-in. The game
# asks getStatus (1) and shows the screen while the answer is 0 (not specified; 1 opted in, 2 opted
# out), then getLegalText (3) for its two texts, and sends setStatus (2) with the player's choice.
# Each player's choice is kept while the server runs, and nothing is done with it.
# The host can write both texts: the launcher's Host server fields, --welcome and --welcome-box, or
# BB_WELCOME_TEXT and BB_WELCOME_BOX. The title and the two buttons are the game's own.
THIRD_PARTY_OPT_IN = 0x86c
OPT_IN_GET_STATUS, OPT_IN_SET_STATUS, OPT_IN_GET_LEGAL_TEXT = 0x1, 0x2, 0x3
OPT_IN_TEXTS = {
    'LOCALIZATION_KEY_BOX_TEXT': 'You are playing on a private server. It has no connection to the NHL or EA, '
                                 'and nothing you choose here is shared with them.',
    'LOCALIZATION_KEY_HOVER_TEXT': 'Nothing is shared with the NHL or EA. Choose Continue to go on.',
}
WELCOME_MOST = {'LOCALIZATION_KEY_BOX_TEXT': 400, 'LOCALIZATION_KEY_HOVER_TEXT': 200}  # characters, ours
_opt_in = {}  # player id: his answer


def set_welcome(text=None, box=None):
    """The host's own words for the screen; an empty one leaves the text above."""
    for key, words in (('LOCALIZATION_KEY_BOX_TEXT', text), ('LOCALIZATION_KEY_HOVER_TEXT', box)):
        words = ' '.join(''.join(c if c.isprintable() else ' ' for c in words or '').split())
        if words:
            OPT_IN_TEXTS[key] = words[:WELCOME_MOST[key]]


def _opt_in_player():
    return base.asking.id if base.asking else None


def opt_in_status(request) -> bytes:
    return encode_struct([('STTS', INT, _opt_in.get(_opt_in_player(), 0))])


def opt_in_set_status(request) -> bytes:
    _opt_in[_opt_in_player()] = answer = _request_value(request, 'STTS', 0) or 0
    print(f'{base.stamp()} opt-in screen: {base.asking.name if base.asking else "a player"} answered {answer}', flush=True)
    return opt_in_status(request)


def opt_in_legal_text(request) -> bytes:
    return encode_struct([('KLSM', MAP, (STRING, STRING, sorted(OPT_IN_TEXTS.items())))])


base.HANDLERS[(THIRD_PARTY_OPT_IN, OPT_IN_GET_STATUS)] = opt_in_status
base.HANDLERS[(THIRD_PARTY_OPT_IN, OPT_IN_SET_STATUS)] = opt_in_set_status
base.HANDLERS[(THIRD_PARTY_OPT_IN, OPT_IN_GET_LEGAL_TEXT)] = opt_in_legal_text


# Census data (component 0xa; commands from the eboot's name table at 0x586cb30: 1 subscribe,
# 2 unsubscribe, 3 getRegionCounts, 4 getLatestCensusData, 5 subscribeToCensusDataUpdates;
# notification 1 NotifyServerCensusData). Online Versus asks getLatestCensusData for its
# matchmaking census ("players searching") and fell back to "Press X to start" when it got nothing.
# The answer is a NotifyServerCensusData, as the reply and as the notification: GameManager, Clubs
# and UserManager censuses (variable TDFs; their TDF ids are the second word of their
# TypeDescriptions) with the players online and nobody in games or matchmaking. The game's reader of
# the reply (eboot 0x2fac930) needs two of them, Clubs (the World of CHEL club numbers) and then
# GameManager, where it stops reading: without the Clubs one, or with it after GameManager, the hub's
# footer step (nhl:play-online:hub:footer:info:get) failed and Online Versus showed "Failed to retrieve data" (9999).
# Time values are plain integers on the wire (microseconds). The game's reader (eboot 0x34d71e0)
# accepts wire types 0 to 10 and 12, never 11 (blaze_tdf's TIME). It does not step over a value of a
# wrong type either, so all that follows is lost: sent as TIME, the three times below cost the game
# the counts, and it resubscribed 15 times a second.
CENSUS = 0xa
CENSUS_SUBSCRIBE, CENSUS_LATEST, CENSUS_UPDATES = 0x1, 0x4, 0x5
NOTIFY_SERVER_CENSUS_DATA = 0x1
GAME_MANAGER_CENSUS, USER_MANAGER_CENSUS, CLUBS_CENSUS = 0x558ce4ac, 0x220c16c2, 0xf91051a8
CENSUS_PERIOD, CENSUS_TIMEOUT, CENSUS_RESUBSCRIBE = 60_000_000, 180_000_000, 30_000_000  # microseconds


def census_data() -> bytes:
    online = len(base.ONLINE)
    game_manager = [('AGN', INT, 0), ('GGN', INT, 0), ('JPN', INT, 0), ('LSN', INT, online),
                    ('MMCD', STRUCT, []), ('MMSN', INT, 0), ('NUMM', INT, 0), ('PIGG', INT, 0)]
    # members in clubs, clubs, clubs with somebody online: this server has no clubs
    clubs = [('OCM', INT, 0), ('TCM', INT, 0), ('TNC', INT, 0), ('TOC', INT, 0)]
    return encode_struct([
        ('CNP', INT, CENSUS_PERIOD), ('NTMT', INT, CENSUS_TIMEOUT), ('RTMT', INT, CENSUS_RESUBSCRIBE),
        ('TDFL', LIST, (STRUCT, [
            # The game stops reading at the GameManager census: the Clubs one has to come before it.
            [('TDF', VARIABLE, (CLUBS_CENSUS, clubs))],
            [('TDF', VARIABLE, (USER_MANAGER_CENSUS, []))],
            [('TDF', VARIABLE, (GAME_MANAGER_CENSUS, game_manager))],
        ])),
    ])


def _queue_census(what):
    data = census_data()
    for writer in list(base.CONNECTIONS.values()):
        _pending_notes.append((writer, base.Frame(CENSUS, NOTIFY_SERVER_CENSUS_DATA, 0, NOTIFICATION, data)))
    print(f'{base.stamp()} census: {what}; {len(base.ONLINE)} online, nobody matchmaking', flush=True)
    return data


def census_subscribe(request) -> bytes:
    _queue_census('subscribed')
    return b''


def census_latest(request) -> bytes:
    return _queue_census('latest asked')


def census_updates(request) -> bytes:
    print(f'{base.stamp()} census: updates subscribed', flush=True)
    return encode_struct([('CNP', INT, CENSUS_PERIOD), ('NTMT', INT, CENSUS_TIMEOUT),
                          ('RTMT', INT, CENSUS_RESUBSCRIBE)])


base.HANDLERS[(CENSUS, CENSUS_SUBSCRIBE)] = census_subscribe


# UserSessions lookupUsersIdentification (0x7802 cmd 0xf; the eboot's command names at 0x586d1b0
# start at cmd 1). The Online Versus hub asks it for the players it shows (job
# nhl-data:online-user:profiles:list:get) and answers "Failed to retrieve data" (code 9999) when
# nobody comes back. The reply is a LookupUsersResponse: ULST, the UserIdentification of every
# asked user the server knows (by blaze id, name or PSN id).
USER_SESSIONS = 0x7802
LOOKUP_USERS_IDENTIFICATION = 0xf


def _find_account(user):
    accounts = list(base.IDENTITIES.accounts.values())
    blaze_id = _request_value(user, 'ID', 0) or 0
    name = _request_value(user, 'NAME', '') or ''
    external = _request_value(user, 'EXID', 0) or 0
    for account in accounts:
        if (blaze_id and account.id == blaze_id) or (name and account.name == name) \
                or (external and account.psn_id == external):
            return account
    return None


def user_identification(account):
    return [('AID', INT, account.id), ('ALOC', INT, 1701729619), ('CNTY', INT, 21843), ('EXBB', BLOB, b''),
            ('EXID', INT, account.psn_id), ('ID', INT, account.id), ('NAME', STRING, account.name),
            ('NASP', STRING, 'cem_ea_id'), ('ORIG', INT, account.id), ('PIDI', INT, account.id)]


class _AskedUser:
    """A user the game asked about that never signed in to this server (a PSN friend, a player
    from an earlier session): answered with what the game itself sent, so the hub lists him
    instead of failing the whole lookup with "Failed to retrieve data"."""

    def __init__(self, blaze_id, name, psn_id):
        self.id = blaze_id or psn_id
        self.name = name or f'Player{self.id % 100000}'
        self.psn_id = psn_id or blaze_id


def _asked_user(user):
    blaze_id = _request_value(user, 'ID', 0) or 0
    name = _request_value(user, 'NAME', '') or ''
    external = _request_value(user, 'EXID', 0) or 0
    return blaze_id, name, external


def lookup_users_identification(request) -> bytes:
    asked = (_request_value(request, 'ULST', (STRUCT, [])) or (STRUCT, []))[1]
    answer, known, echoed = [], [], []
    for user in asked:
        account = _find_account(user)
        if account is not None:
            answer.append(account)
            known.append(account.name)
            continue
        blaze_id, name, external = _asked_user(user)
        if blaze_id or external or name:
            stand_in = _AskedUser(blaze_id, name, external)
            answer.append(stand_in)
            echoed.append((blaze_id, name, external))
    print(f'{base.stamp()} users: lookup of {len(asked)}: known {known}, unknown answered as asked '
          f'(id, name, psn) {echoed}', flush=True)
    return encode_struct([('ULST', LIST, (STRUCT, [user_identification(a) for a in answer]))])


base.HANDLERS[(USER_SESSIONS, LOOKUP_USERS_IDENTIFICATION)] = lookup_users_identification
base.HANDLERS[(CENSUS, CENSUS_LATEST)] = census_latest
base.HANDLERS[(CENSUS, CENSUS_UPDATES)] = census_updates


# Matchmaking and game sessions (GameManager, tools/ufc3_games.py). The messages carry the same tags
# as UFC 3's (out/nhl19-tdf-schema.txt), but UFC's server takes one scenario name, its own criteria
# and two seats only. Two players who search for the same thing are put into one game. The server is
# a private one, so nobody is turned away over skill or region; only what makes a game impossible
# (MUST_MATCH below) keeps two players apart.
MAX_SEATS = 12


class NhlPlayer(ufc3_games.Player):
    """A player with attributes: NHL 19's lobby keeps side, controller and position in them."""

    def __init__(self, account, writer, pnet, slot):
        super().__init__(account, writer, pnet, slot)
        self.attributes = {}

    def replicated(self, game):
        player = super().replicated(game)
        player['PATT'] = (MAP, (STRING, STRING, sorted(self.attributes.items())))
        return player


ufc3_games.Player = NhlPlayer  # before anything makes one


class NhlGame(ufc3_games.Game):
    """A game with the seats NHL 19 asks for (up to 12), where UFC's takes exactly two."""

    def __init__(self, request, host):
        request = Struct(request)
        settings = Struct(ufc3_games.field(request, 'GMCD', STRUCT, Struct()))
        seats = ufc3_games.field(settings, 'PMAX', INT, 2)
        settings['PMAX'] = (INT, 2)  # what UFC's constructor accepts
        request['GMCD'] = (STRUCT, settings)
        super().__init__(request, host)
        self.capacity = min(max(seats, 2), MAX_SEATS)


_ufc3_reachable_pnet = ufc3_games.reachable_pnet


def reachable_pnet(pnet, peer_ip: str):
    """As UFC's, but two copies of the game on this PC keep the addresses they were given
    (BB_LOCAL_ADDRESS, 127.0.0.2 and up): there the LAN address would lead both to the same one."""
    own = pnet.value.get('INIP') if isinstance(pnet, ufc3_games.Union) and isinstance(pnet.value, dict) else None
    ip = Struct(own[1]).get('IP', (INT, 0))[1] if own else 0
    if peer_ip.startswith('127.') and ip >> 24 == 127 and ip != 0x7f000001:
        end = Struct(own[1])
        end.setdefault('MACI', (INT, 0))
        pair = Struct(pnet.value)
        pair.update(INIP=(STRUCT, end), EXIP=(STRUCT, Struct(end)))
        return ufc3_games.Union(pnet.member, pnet.tag, pnet.type, pair)
    return _ufc3_reachable_pnet(pnet, peer_ip)


ufc3_games.reachable_pnet = reachable_pnet


def _criterion_text(value):
    """A scenario attribute's value as text: the string or number itself, a list's first entry."""
    if isinstance(value, tuple) and len(value) == 3 and value[0] == 'generic':
        value = value[2]
    if isinstance(value, tuple) and len(value) == 2:
        value = value[1]
    if isinstance(value, (list, tuple)):
        value = value[0] if value else ''
    return value if isinstance(value, str) else str(value)


def _criteria(request) -> dict:
    attributes = request.get('SCNA')
    entries = attributes[1][2] if attributes else []
    return {str(name): _criterion_text(value) for name, value in entries}


# The attributes of the game a search asks for: the scenario attribute SA_GAMEATTRIBUTE_<key> and the
# name the game reads it by ("sagameattributetag" and "attributename" in its settings files, nhl/data/
# common/gamemodes/matchmaking/online_playnow_casual_h2h.json; the last six are the eboot's own).
GAME_ATTRIBUTES = {
    'GAMEMODE': 'NHL_GameType', 'LEAGUERULES': 'NHL_Rules', 'PERIODLENGTH': 'NHL_PeriodLength',
    'INJURIES': 'NHL_Injuries', 'FIGHTING': 'NHL_Fighting', 'PENALTIES': 'NHL_Penalties',
    'ICING': 'NHL_Icing', 'OFFSIDES': 'NHL_Offsides', 'TIEBREAKER': 'NHL_Tiebreaker',
    'GOALIECONTROL': 'NHL_ShootoutGoalieControl', 'SKILLLEVEL': 'NHL_SkillLevel',
    'GAMESTYLE': 'NHL_GameStyle',
    'SHOOTOUTRULES': 'NHL_ShootoutRules', 'SHOOTOUTSHOTS': 'NHL_ShootoutShotsPerRound',  # Online Shootout
    'ROSTERCRC': 'NHL_RosterCRC', 'TUNERSETCRC': 'NHL_TunerCRC', 'PLAYERCLASSCRC': 'NHL_PlayerClassCRC',
    'MATCHUPHASH': 'NHL_MatchupHash', 'HOSTSIDE': 'NHL_HostSide', 'PRIVATEGAMEKEY': 'NHL_PrivateGameKey',
}
# NHL Threes searches without its own rules, but the match needs them: the host copies them from the match's
# attributes into the lobby (eboot 0x2579240; all five or none, and only with OUGS in the lobby's rules).
# Without them both games stay on an empty screen for good, reading a rule that is not there (0x10b524d).
# Type: 0 timed periods, 1 race to goals. The other numbers are the game's own for unranked Threes
# (gm_3on3_vs_unranked.json); what EA used online is not known. Period length 1 to 4, goal limit 1 to 10.
THREES_RULES = {'NHL_StipulationPeriodLength': '2', 'NHL_StipulationGoalLimit': '5',
                'NHL_StipulationWinByTwo': '0', 'NHL_StipulationMoneyPucks': '1'}
THREES_RULE_TYPES = {'18': '0', '19': '1'}  # by game type (NHL_GameType)
# What the game itself asks to be the same ("MatchExact"), with a name for the log. After the match it
# compares roster and tuner once more and leaves when they differ (eboot 0x15ef670).
MUST_MATCH = (('GAMEMODE', 'game mode'), ('ROSTERCRC', 'roster'), ('TUNERSETCRC', 'gameplay tuner'),
              ('PLAYERCLASSCRC', 'player classes'), ('MATCHUPHASH', 'matchmaking hash'),
              ('PRIVATEGAMEKEY', 'private game key'))
GAME_ATTRIBUTE = 'SA_GAMEATTRIBUTE_'


def game_attributes(criteria) -> dict:
    return {name: criteria[GAME_ATTRIBUTE + key] for key, name in GAME_ATTRIBUTES.items()
            if GAME_ATTRIBUTE + key in criteria}


def differences(one, two) -> list:
    """What keeps two searches apart, in words."""
    return [what for key, what in MUST_MATCH
            if one.get(GAME_ATTRIBUTE + key) != two.get(GAME_ATTRIBUTE + key)]


# The settings a player's own game was last created with: the matched game copies them, as nothing
# else says what NHL 19 expects there (game settings, topology, report name, attributes).
_last_created = {}


def matchmake(request, account, writer, peer_ip, log):
    """startMatchmakingScenario for NHL 19: the first player waits, the second one starts the game."""
    games = ufc3_games
    from ufc3_auth import user_added, user_updated
    request = request or Struct()
    common = Struct(games.field(request, 'CMGD', STRUCT, Struct()))
    version = games.field(common, 'GVER', STRING, '') or ''
    scenario = games.field(request, 'SCNM', STRING, '') or ''
    pnet = games.reachable_pnet(games.field(common, 'PNET', games.UNION, games.Union()), peer_ip)
    criteria = _criteria(request)
    log(f'matchmaking: {account.name} asks for scenario "{scenario}", version "{version}", '
        f'criteria {criteria}, address {games.describe_pnet(pnet)}')
    notes = games.expire(log)
    msid = next(games._scenario_ids)
    if games.game_of(account.id):
        notes += games.leave(account.id, log, games.PLAYER_LEFT)
    notes += games.drop_search(account.id, log)
    other = next((s for s in games.SEARCHES if s.account.id != account.id
                  and s.scenario == scenario and s.version == version
                  and not differences(s.criteria, criteria)), None)
    if other is None:
        games.SEARCHES.append(games.Search(account, writer, pnet, msid, scenario, criteria, version))
        for waiting in games.SEARCHES:
            if waiting.account.id != account.id:
                apart = differences(waiting.criteria, criteria)
                log(f'matchmaking: {waiting.account.name} searches too, for "{waiting.scenario}" '
                    f'version "{waiting.version}": not the same'
                    f'{" (different " + ", ".join(apart) + ")" if apart else ""}, no match')
        log(f'matchmaking {msid}: {account.name} waits for an opponent')
        return encode_struct(Struct(MSID=(INT, msid))), notes
    games.SEARCHES.remove(other)
    template = _last_created.get(other.account.id) or _last_created.get(account.id)
    settings = Struct(template or games.MATCH_GAME)
    gmcd = Struct(games.field(settings, 'GMCD', STRUCT, Struct()))
    if template is None:
        settings['GTYP'] = (STRING, '')
    attributes = dict(games.string_map(gmcd, 'ATTR', (STRING, STRING, [])))
    attributes.update(game_attributes(other.criteria))
    if attributes.get('NHL_GameType') in THREES_RULE_TYPES:
        attributes.update(THREES_RULES, NHL_StipulationType=THREES_RULE_TYPES[attributes['NHL_GameType']])
    gmcd['ATTR'] = (MAP, (STRING, STRING, sorted(attributes.items())))
    flags = other.criteria.get('SA_CREATEGAME_GAMESETTINGS', '')
    if flags.isdecimal():
        gmcd['GSET'] = (INT, int(flags))
    settings['GMCD'] = (STRUCT, gmcd)
    settings['CMGD'] = (STRUCT, Struct(GGTY=(INT, 0), GVER=(STRING, version)))
    host = games.Player(other.account, other.writer, other.pnet, 0)
    game = games.Game(settings, host)
    guest = games.Player(account, writer, pnet, 1)
    host.matched = guest.matched = True
    game.players.append(guest)
    games.GAMES[game.gid] = game
    log(f'matchmaking: {host.account.name} (host, {games.describe_pnet(other.pnet)}) vs {account.name} '
        f'({games.describe_pnet(pnet)}) in new game {game.gid}, {game.capacity} seats, settings from '
        f'{"the player" if template else "UFC 3 (a guess)"}, attributes {attributes}')
    for to, who in ((host, guest), (guest, host)):
        for command, body in ((2, user_added(who.account, who.pnet)), (5, user_updated(who.account))):
            notes.append((to.writer, base.Frame(USER_SESSIONS, command, 0, NOTIFICATION, body)))
    host.search, guest.search = other.msid, msid
    for player, result in ((host, 0), (guest, 1)):  # SUCCESS_CREATED_GAME, SUCCESS_JOINED_NEW_GAME
        found = Struct(FIT=(INT, 100), MAXF=(INT, 100), MSCD=(INT, player.search), MSID=(INT, player.search),
                       RSLT=(INT, result), USID=(INT, player.account.id))
        reason = games.Union(3, 'MMSC', STRUCT, found)
        notes.append((player.writer, base.Frame(games.GAME_MANAGER, games.NOTIFY_GAME_SETUP, 0, NOTIFICATION,
                                                game.setup(player, reason=reason))))
    return encode_struct(Struct(MSID=(INT, msid))), notes


# Game groups. The pre-game screen (nhl:online:game-setup:enter) opens a group for the player and his
# party with createOrJoinGame (0x2d: a CreateGameRequest with GGTY 1 and the topology "disabled"),
# before and next to any match. UFC's code allows a player one game, so groups live in a pool of
# their own; a request that names a group's id runs on that pool.
CREATE_OR_JOIN_GAME = 0x2d
GROUP_TYPE, GAME_GROUP_INITIALIZED = 1, 0x10  # GameType, GameState (from other Blaze 15 titles)
GROUPS = {}


class NhlGroup(NhlGame):
    def __init__(self, request, host):
        super().__init__(request, host)
        self.persisted = ufc3_games.field(Struct(request), 'PGID', STRING, '') or self.uuid
        self.state = GAME_GROUP_INITIALIZED
        self.finalized = True
        # The one attribute comes without a name: the game mode, whose name is the server's to say
        # (NotifyGameSetup's MNAM, "GameMode"). Sent back as it came too, in case the game reads that.
        self.attributes = sorted(set(self.attributes) | {(name or 'GameMode', value)
                                                         for name, value in self.attributes})

    def data(self):
        data = super().data()
        data.update(GGTY=(INT, GROUP_TYPE), PGID=(STRING, self.persisted))
        return data


def _in_groups(call, *args, **kwargs):
    pool, ufc3_games.GAMES = ufc3_games.GAMES, GROUPS
    try:
        return call(*args, **kwargs)
    finally:
        ufc3_games.GAMES = pool


# setPlayerAttributes: the lobby's "controllersinfo" (side, controller, position), which its screen
# shows once the server has told every member (NotifyPlayerAttribChange).
SET_PLAYER_ATTRIBUTES, NOTIFY_PLAYER_ATTRIB_CHANGE = 0x8, 0x5a


def set_player_attributes(request, account, writer, log):
    games = ufc3_games
    game = games.GAMES.get(games.field(request, 'GID', INT))
    member = game and game.find(account.id)
    if not member or member.writer is not writer:
        raise games.GameError('unknown game or nonmember')
    pid = games.field(request, 'PID', INT, account.id)
    player = game.find(pid)
    if not player or (pid != account.id and game.host.account.id != account.id):
        raise games.GameError('not this player\'s attributes to set')
    changed = dict(games.string_map(request, 'ATTR'))
    player.attributes.update(changed)
    log(f'game {game.gid}: {player.account.name} set {changed}')
    return b'', games.notice(game.players, NOTIFY_PLAYER_ATTRIB_CHANGE, Struct(
        ATTR=(MAP, (STRING, STRING, sorted(changed.items()))), GID=(INT, game.gid), PID=(INT, pid)))


# Messaging sendMessage (0xf, 1): the lobby's requests and answers between members (TYPE is four
# letters, e.g. "jsrq" join side request, "jsrs" its answer), sent to a game (4, 1) or a group (4, 2).
# The other members get a NotifyMessage (0x1), a ServerMessage around it. The sender's own game has
# acted already. In a match only the host may set the game's attributes, so the guest asks him with
# "spab" ("teaminfo_1=..."): without the delivery both stayed on the search screen.
MESSAGING, SEND_MESSAGE, NOTIFY_MESSAGE = 0xf, 0x1, 0x1


def send_message(request) -> bytes:
    kind = (_request_value(request, 'TYPE', 0) or 0).to_bytes(4, 'big').decode('latin-1')
    text = [value for _, value in (_request_value(request, 'ATTR') or (0, 0, []))[2]]
    number = next(_message_ids)
    sender, others = base.asking, []
    component, entity = _request_value(request, 'TTYP', (0, 0)) or (0, 0)
    pool = {1: ufc3_games.GAMES, 2: GROUPS}.get(entity, {}) if component == ufc3_games.GAME_MANAGER else {}
    for gid in (_request_value(request, 'TIDS', (INT, [])) or (INT, []))[1]:
        game = pool.get(gid)
        if game and sender and game.find(sender.id):
            others += [p for p in game.players if p.account.id != sender.id]
    if others:
        message = encode_struct([
            ('FLAG', INT, 0), ('MGID', INT, number), ('PYLD', STRUCT, request),
            ('SRCE', OBJID, (*USER_ENTITY, sender.id)), ('TIME', INT, int(time.time())),
            ('USER', STRUCT, [('EXID', INT, sender.psn_id), ('ID', INT, sender.id), ('NAME', STRING, sender.name),
                              ('NASP', STRING, 'cem_ea_id')])])
        _pending_notes.extend((p.writer, base.Frame(MESSAGING, NOTIFY_MESSAGE, 0, NOTIFICATION, message))
                              for p in others)
    print(f'{base.stamp()} lobby message "{kind}": {text}'
          f'{" from " + sender.name if sender else ""}{" -> " + ", ".join(p.account.name for p in others) if others else ""}',
          flush=True)
    return encode_struct([('MGID', INT, number), ('MIDS', LIST, (INT, [number]))])


_message_ids = itertools.count(1)
base.HANDLERS[(MESSAGING, SEND_MESSAGE)] = send_message


# GameReporting (0x1c) submitGameReport (1): how a match ended, sent by the host's game when it is over
# or the other player has left. The reply is empty; the outcome comes as a ResultNotification (0x72),
# and the game waits for it on a black screen (step postgame:enter). Nothing is kept: no records here.
GAME_REPORTING, SUBMIT_GAME_REPORT, RESULT_NOTIFICATION = 0x1c, 0x1, 0x72
_history_ids = itertools.count(1)


def submit_game_report(request) -> bytes:
    report = _request_value(request, 'RPRT') or {}
    gsid = _request_value(report, 'GRID', 0) or 0
    writers = [p.writer for game in ufc3_games.GAMES.values() if game.gsid == gsid for p in game.players]
    own = base.CONNECTIONS.get(base.asking.id) if base.asking else None
    if own is not None and own not in writers:
        writers.append(own)
    note = encode_struct(Struct(EROR=(INT, 0), FNL=(INT, 1), GHID=(INT, next(_history_ids)), GRID=(INT, gsid)))
    _pending_notes.extend((w, base.Frame(GAME_REPORTING, RESULT_NOTIFICATION, 0, NOTIFICATION, note)) for w in writers)
    print(f'{base.stamp()} match report for game {gsid} from {base.asking.name if base.asking else "a player"}: '
          f'result sent to {len(writers)} player(s)', flush=True)
    return b''


base.HANDLERS[(GAME_REPORTING, SUBMIT_GAME_REPORT)] = submit_game_report

# Recent Games asks for a view of the past matches: what it is (8, by name, "SORecentGames") and its rows (7).
# The table's columns come with the answer; with an empty one the game sorts by a column that is not there and
# stops for good (eboot 0x278b218). No matches are kept and the columns' layout is not known: an error instead.
GET_GAME_REPORT_VIEW, GET_GAME_REPORT_VIEW_INFO = 0x7, 0x8


def no_recent_games(request) -> bytes:
    raise base.Refused('no past matches are kept (Recent Games)')


base.HANDLERS[(GAME_REPORTING, GET_GAME_REPORT_VIEW)] = no_recent_games
base.HANDLERS[(GAME_REPORTING, GET_GAME_REPORT_VIEW_INFO)] = no_recent_games


def create_or_join_group(request, account, writer, peer_ip, log):
    games = ufc3_games
    request = Struct(request or {})
    common = Struct(games.field(request, 'CMGD', STRUCT, Struct()))
    if games.field(common, 'GGTY', INT, 0) != GROUP_TYPE:
        raise games.GameError('createOrJoinGame is only known for game groups')
    pnet = games.reachable_pnet(games.field(common, 'PNET', games.UNION, games.Union()), peer_ip)
    host = games.Player(account, writer, pnet, 0)
    group = NhlGroup(request, host)
    notes = _in_groups(_ufc3_leave, account.id, log, games.PLAYER_LEFT)
    GROUPS[group.gid] = group
    log(f'group {group.gid} opened by {account.name} (name {group.persisted}, {group.capacity} seats, '
        f'attributes {dict(group.attributes)})')
    notes.append((writer, base.Frame(games.GAME_MANAGER, games.NOTIFY_GAME_SETUP, 0, NOTIFICATION,
                                     group.setup(host, 0))))
    return encode_struct(Struct(GID=(INT, group.gid), JGS=(INT, 0))), notes  # JoinGameResponse: joined


_ufc3_leave = ufc3_games.leave


def leave_games(account_id, log, reason=ufc3_games.BLAZESERVER_CONN_LOST, writer=None):
    """UFC's leave; when a connection ended (writer given) the player's group closes too."""
    notes = _ufc3_leave(account_id, log, reason, writer=writer)
    if writer is not None:
        notes += _in_groups(_ufc3_leave, account_id, log, reason, writer=writer)
    return notes


ufc3_games.leave = leave_games
_ufc3_game_handle = ufc3_games.handle


# GameSetup (component 0x818, NHL's own): getOnlineGameSetupConfig (1) asks for the rules of a mode
# (GSGT; 1 = Online Versus) and gets an OnlineGameSetupConfig. With an empty answer the game asked for
# a group with 0 seats. EA's values are not known: these are guesses for one player a side.
GAME_SETUP = 0x818
GET_ONLINE_GAME_SETUP_CONFIG = 0x1


MATCHMAKING, PLAY_CPU, PLAY_FRIENDS = 0, 1, 2
ONLINE_GAME_TYPES = ((MATCHMAKING, 1, 1), (PLAY_FRIENDS, 0, 2))  # (type, one side only, players)
# Lobbies that go on after the two have met: NHL Threes picks players and an arena then. With this step off
# the lobby goes straight to setting up the match (state 4), where the game no longer tells its screens what
# changed in the lobby (eboot 0x256e1b0: only in state 3): both were ready and neither screen heard of it.
POST_MATCHUP_MODES = {18, 19}


def online_game_setup_config(request) -> bytes:
    mode = _request_value(request, 'GSGT', 0)
    team = Struct({tag: (INT, 1) for tag in ('TEIN', 'TELI', 'TESL', 'TEST')})  # lines and strategies editable
    print(f'{base.stamp()} game setup: rules of mode {mode} asked', flush=True)
    return encode_struct(Struct(
        OCTC=(STRUCT, team), OUTC=(STRUCT, team),
        # What this lobby can start (the names are the game's, eboot 0x111f5d0): the players' PCs and
        # controllers each needs, and whether it takes one side only (else both need a player).
        OGCM=(MAP, (INT, STRUCT, [
            (kind, Struct(GISS=(INT, one_side), GMCL=(INT, players), GMCO=(INT, players)))
            for kind, one_side, players in ONLINE_GAME_TYPES])),
        OEGS=(INT, 1),  # game settings editable
        OITB=(INT, 1),  # team based
        OMCO=(INT, 2), OMCS=(INT, 1), OMLC=(INT, 1),  # controllers: in all, a side, on one PC
        # Ready required: off. With it on, only players marked ready count towards a game type (eboot
        # 0x258c550), and Online Versus' lobby has no way to say so: no type was ever offered.
        ORDR=(INT, 0),
        # Named players who must be there: none. Any other number makes the lobby take side leaders only
        # from its 'requiredusers' list (eboot 0x259bf40); ours is empty, so nobody could press ready.
        OTMR=(INT, 0),
        OUSS=(INT, 1), OUTD=(INT, 1),  # side slots, team data
        OPME=(INT, int(mode in POST_MATCHUP_MODES)),
        OUGS=(INT, int(mode in POST_MATCHUP_MODES))))  # the match has Threes rules (THREES_RULES)


base.HANDLERS[(GAME_SETUP, GET_ONLINE_GAME_SETUP_CONFIG)] = online_game_setup_config

# Ready, then the search: the lobby asks which settings it can offer (none here: the empty reply will do)
# and, with the values picked, what kind of match to look for. The name picks the game's own settings for
# the search (nhl/data/common/gamemodes/matchmaking/; the names it takes are listed in service-defs/data/
# matchmaking/rules.json there). With no name, or one not on that list, the game finds no settings and
# reads from address 0 (eboot 0x10fb06d): the search screen stays for good and no request comes.
GET_MATCHMAKING_GAME_TYPE = 0x5
MATCHMAKING_GAME_TYPE = 'ONLINE_PLAYNOW_CASUAL_H2H'  # exactly 2 players, no dirtycast: player to player
# By lobby (MGGS, the number the rules are asked with too), in the order of the eboot's list of lobbies
# (ONLINE_PLAY_NOW_SETUP, ONLINE_SHOOTOUT_SETUP, ... at 0x4d1deaa). Both have been played. Shootout's
# "competitive" settings are the twin of Online Versus' above (2 players, no dirtycast, a scenario of their
# own); the "unranked" ones name no scenario.
# NHL Threes' lobby asks with the match type itself: 18 timed periods (seen on 2027-01-01), so 19 should be the
# race to goals. Both types allow up to 6 players on EA's match servers (dirtycast), but this server makes
# matches of two, connected directly.
MATCHMAKING_GAME_TYPES = {1: MATCHMAKING_GAME_TYPE, 2: 'ONLINE_SHOOTOUT_COMPETITIVE',
                          18: 'GM3ON3_TIMEDPERIODS_OTP', 19: 'GM3ON3_RACEGOALS_OTP'}


def matchmaking_game_type(request) -> bytes:
    users, mode = _request_value(request, 'MGCT', 1), _request_value(request, 'MGGS', 0)
    kind = MATCHMAKING_GAME_TYPES.get(mode, MATCHMAKING_GAME_TYPE)
    print(f'{base.stamp()} game setup: match type asked for {users} user(s), mode {mode}: {kind}'
          f'{"" if mode in MATCHMAKING_GAME_TYPES else " (MODE NOT KNOWN: Online Versus is a guess)"}', flush=True)
    return encode_struct(Struct(MGCT=(INT, users), MGGT=(STRING, kind),
                                MHGO=(INT, _request_value(request, 'MHGO', 0))))


base.HANDLERS[(GAME_SETUP, GET_MATCHMAKING_GAME_TYPE)] = matchmaking_game_type


def game_handle(command, request, account, writer, peer_ip, log):
    """GameManager requests, with every refusal explained in the log."""
    try:
        gid = request and (_request_value(request, 'GID') or _request_value(request, 'CGID'))
        mask = _request_value(request, 'GSTM') if request else None
        if command == ufc3_games.SET_GAME_SETTINGS and mask is not None:
            # Only the settings in the mask change. The host closes a found match to others this way
            # (mask 0xf, value 0) and goes on when the notice says that those are off (0x256d674).
            game = GROUPS.get(gid) or ufc3_games.GAMES.get(gid)
            if game:
                request = Struct(request)
                request['GSET'] = (INT, (game.gset & ~mask) | (_request_value(request, 'GSET', 0) & mask))
        if command == CREATE_OR_JOIN_GAME:
            result = create_or_join_group(request, account, writer, peer_ip, log)
        elif gid not in GROUPS and gid not in ufc3_games.GAMES and command in (
                ufc3_games.UPDATE_PRIMARY_EXTERNAL_SESSION, ufc3_games.MESH_ENDPOINTS_DISCONNECTED):
            # The goodbyes the game sends after it left a group that is already gone.
            result = b'', []
        elif command == SET_PLAYER_ATTRIBUTES:
            run = _in_groups if gid in GROUPS else (lambda call, *args: call(*args))
            result = run(set_player_attributes, request, account, writer, log)
        elif gid in GROUPS:
            result = _in_groups(_ufc3_game_handle, command, request, account, writer, peer_ip, log)
        else:
            result = _ufc3_game_handle(command, request, account, writer, peer_ip, log)
    except ufc3_games.GameError as error:
        log(f'refused: GameManager command 0x{command:x} from {account.name}: {error}')
        raise
    except (AttributeError, IndexError, KeyError, TypeError, ValueError) as error:
        # A layout this server does not know yet: refuse it and keep the connection.
        log(f'refused: GameManager command 0x{command:x} from {account.name}: {type(error).__name__}: {error}')
        raise ufc3_games.GameError('request not understood') from error
    if command == ufc3_games.CREATE_GAME and request:
        _last_created[account.id] = Struct(request)
    if result is None and command != 0xab:  # 0xab: connection statistics, accepted by the caller
        log(f'refused: GameManager command 0x{command:x} from {account.name} is not known here')
    return result


ufc3_games.Game = NhlGame
ufc3_games.matchmake = matchmake
ufc3_games.handle = game_handle


# The online gameplay tuner. After the roster, PLAY does the same for File_Type tuner_h2h. A profile
# that never got one has the code "0" (AITunerSets.CRCValue in Profile0), so "0" means "nothing to
# download": both players then use the game's own tuning. The key's name follows roster_h2h_crc's.
base.CLIENT_CONFIG['tuner_h2h_crc'] = '0'

# The online roster. PLAY in Online Versus compares the check code of the player's saved online roster
# (RosterOnline0) with the config key roster_h2h_crc of NHL_ROSTER (the key's name from Overtime's
# published code, github.com/MatusRiedl/nhl19-pc-online-overtime, MIT). Without the key the game
# searches for a download (File_Type roster_h2h), finds none and stops with "Unable to download
# rosters". A private session needs no download: with patches/NHL19-Private.xml the game takes its own
# roster for current and never compares. This key is only for a test profile that has a saved online
# roster (one from Overtime's servers, say): the save carries its own code, CRCValue in its metadata,
# and both players then need the same save.
ROSTER_SAVE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                           'user-online', 'savedata', '1', 'CUSA11126', 'RosterOnline0')


def roster_code(save):
    """The 54-character check code in a RosterOnline0 save folder, or None."""
    import re
    try:
        with open(os.path.join(save, 'DATA'), 'rb') as f:
            found = re.search(rb'"CRCValue"\s*:\s*"([0-9A-Za-z]{54})"', f.read())
    except OSError:
        return None
    return found[1].decode('ascii') if found else None


def use_roster(save):
    code = roster_code(save)
    if code:
        base.CLIENT_CONFIG['roster_h2h_crc'] = code
        print(f'{base.stamp()} roster: {code[:12]}..., from the saved online roster', flush=True)
    else:
        base.CLIENT_CONFIG.pop('roster_h2h_crc', None)
        print(f"{base.stamp()} roster: the game's own (run the game with "
              'BB_PRIVATE_SESSION=1)', flush=True)
    return code


async def main():
    global QOS_MODE
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--qos', choices=('coordinator', 'none'), default='coordinator',
                   help='QoS config sent in preAuth (see the module docstring)')
    p.add_argument('--ports', default='42230,40443,40080,10041,10744,17502')  # 443/80 arrive at +40000
    p.add_argument('--bind', default='0.0.0.0')
    p.add_argument('--roster', default=ROSTER_SAVE, help='the RosterOnline0 save folder both players have')
    p.add_argument('--welcome', default=os.environ.get('BB_WELCOME_TEXT'), help='text of the "Connect with the NHL" screen')
    p.add_argument('--welcome-box', default=os.environ.get('BB_WELCOME_BOX'), help='text of the blue box there')
    args = p.parse_args()
    set_welcome(args.welcome, args.welcome_box)
    QOS_MODE = args.qos
    print(f'{base.stamp()} NHL 19 server: QoS mode {QOS_MODE}', flush=True)
    use_roster(args.roster)
    sys.argv = [sys.argv[0], '--ports', args.ports, '--bind', args.bind]
    coord = None
    if QOS_MODE == 'coordinator':
        coord = await asyncio.start_server(coordinator, args.bind, COORDINATOR_PORT)
        print(f'{base.stamp()} qos coordinator on {args.bind}:{COORDINATOR_PORT} ({COORDINATOR_HOST})', flush=True)
    try:
        await base.main()
    finally:
        if coord:
            coord.close()


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
