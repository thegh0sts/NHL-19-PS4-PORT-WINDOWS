# SPDX-License-Identifier: GPL-2.0-or-later
"""NHL 19 matchmaking on the private server (tools/nhl19_server.py), with two made-up players."""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
# nhl19_server changes the UFC 3 server's modules it builds on: give it its own copies, so that UFC 3's
# tests in the same run keep the originals.
_shared = {name: sys.modules.pop(name) for name in list(sys.modules) if name.startswith('ufc3_')}
import nhl19_server  # noqa: E402
games = nhl19_server.ufc3_games
for _name in [name for name in sys.modules if name.startswith('ufc3_')]:
    del sys.modules[_name]
sys.modules.update(_shared)
from blaze_tdf import (GENERIC, INT, LIST, MAP, OBJTYPE, STRING, STRUCT, UNION, Struct, Union, _encode_value, decode_struct,  # noqa: E402
                       encode_int, encode_struct, encode_tag)  # noqa: E402
from ufc3_auth import Account  # noqa: E402

HOST, GUEST = Account(1000000001, 111, 'Host'), Account(1000000002, 222, 'Guest')


class Writer:
    def is_closing(self):
        return False


def address(ip):
    end = Struct(IP=(INT, games.ip_int(ip)), MACI=(INT, 0), PORT=(INT, 3659))
    return Union(2, 'VALU', STRUCT, Struct(INIP=(STRUCT, end), EXIP=(STRUCT, end), MACI=(INT, 0)))


def on_the_wire(request):
    """The request as the server gets it: encoded and decoded again."""
    data = encode_struct(request)
    decoded, used = decode_struct(data)
    assert used == len(data)
    return decoded


def generic(value):
    """A scenario attribute as NHL 19 writes it (a request of 2026-12-29): 1, the type's id, the value, 0."""
    if isinstance(value, list):
        body = encode_int(2806890242) + _encode_value(LIST, (STRING, value))
    elif isinstance(value, bool):
        body = encode_int(15) + encode_int(int(value))
    elif isinstance(value, int):
        body = encode_int(4287782179) + encode_int(value)
    else:
        body = encode_int(6) + _encode_value(STRING, value)
    return b'\1' + body + b'\0'


def search(ip, scenario='online_playnow_casual_h2h', version='NHL19_1.60', **changed):
    wanted = {'SA_CREATEGAME_GAMESETTINGS': 265268, 'SA_DESIRED_GAMEMODE': ['23'], 'SA_DESIRED_RANKEDGAME': 2,
              'SA_DESIRED_SINGLEGROUPMATCH': False, 'SA_GAMEATTRIBUTE_GAMEMODE': '23',
              'SA_GAMEATTRIBUTE_PERIODLENGTH': '4', 'SA_GAMEATTRIBUTE_ROSTERCRC': 'Ab1' * 18,
              'SA_GAMEATTRIBUTE_TUNERSETCRC': '0', 'SA_TEAM_ID': '23', **changed}
    data = encode_struct(Struct(CMGD=(STRUCT, Struct(GVER=(STRING, version), PNET=(UNION, address(ip))))))
    data += encode_tag('SCNA') + bytes([MAP, STRING, GENERIC]) + encode_int(len(wanted))
    for name, value in sorted(wanted.items()):
        data += _encode_value(STRING, name) + generic(value)
    data += encode_struct(Struct(SCNM=(STRING, scenario)))
    decoded, used = decode_struct(data)
    assert used == len(data)
    return decoded


def create(ip, seats):
    return on_the_wire(Struct(
        CMGD=(STRUCT, Struct(GVER=(STRING, '1.60'), PNET=(UNION, address(ip)))),
        GMCD=(STRUCT, Struct(ATTR=(MAP, (STRING, STRING, [('Mode', '7')])), GSET=(INT, 5), NTOP=(INT, 130),
                             PMAX=(INT, seats), PRES=(INT, 1), VOIP=(INT, 0))),
        GTYP=(STRING, 'report')))


class Matchmaking(unittest.TestCase):
    def setUp(self):
        games.GAMES.clear()
        games.SEARCHES.clear()
        nhl19_server._last_created.clear()
        self.lines = []
        self.writers = {HOST.id: Writer(), GUEST.id: Writer()}

    def send(self, command, request, account, ip):
        return games.handle(command, request, account, self.writers[account.id], ip, self.lines.append)

    def setups(self, notes):
        return {id(w): decode_struct(f.payload)[0] for w, f in notes
                if (f.component, f.command) == (games.GAME_MANAGER, games.NOTIFY_GAME_SETUP)}

    def pair(self, **second):
        self.send(games.START_MATCHMAKING_SCENARIO, search('192.168.1.10'), HOST, '192.168.1.10')
        _, notes = self.send(games.START_MATCHMAKING_SCENARIO, search('192.168.1.11', **second), GUEST, '192.168.1.11')
        return self.setups(notes)

    def test_two_searches_make_one_game(self):
        setups = self.pair()
        self.assertEqual(set(setups), {id(w) for w in self.writers.values()})
        for setup in setups.values():
            names = [p['NAME'][1] for p in setup['PROS'][1][1]]
            self.assertEqual(names, ['Host', 'Guest'])
            game = setup['GAME'][1]
            self.assertEqual(dict(game['ATTR'][1][2]), {
                'NHL_GameType': '23', 'NHL_PeriodLength': '4', 'NHL_RosterCRC': 'Ab1' * 18, 'NHL_TunerCRC': '0'})
            self.assertEqual((game['GSET'][1], game['MCAP'][1]), (265268, 2))
        results = sorted(s['REAS'][1].value['RSLT'][1] for s in setups.values())
        self.assertEqual(results, [0, 1])

    def test_two_copies_on_one_pc_get_each_others_address(self):
        self.send(games.START_MATCHMAKING_SCENARIO, search('127.0.0.2'), HOST, '127.0.0.2')
        _, notes = self.send(games.START_MATCHMAKING_SCENARIO, search('127.0.0.3'), GUEST, '127.0.0.3')
        for setup in self.setups(notes).values():
            seats = [p['PNET'][1].value for p in setup['PROS'][1][1]]
            for tag in ('INIP', 'EXIP'):
                self.assertEqual([s[tag][1]['IP'][1] for s in seats],
                                 [games.ip_int('127.0.0.2'), games.ip_int('127.0.0.3')])
        self.assertEqual(len(self.setups(notes)), 2)

    def test_messages_reach_the_other_player(self):
        """The guest asks the host to set his team ("spab"): nobody else may set it."""
        self.pair()
        gid = next(iter(games.GAMES))
        request = on_the_wire(Struct(ATTR=(MAP, (INT, STRING, [(65282, 'teaminfo_1=0|16|1608|1609|0')])),
                                     FLAG=(INT, 0), TIDS=(LIST, (INT, [gid])), TTYP=(OBJTYPE, (4, 1)),
                                     TYPE=(INT, int.from_bytes(b'spab', 'big'))))
        nhl19_server._pending_notes.clear()
        nhl19_server.base.asking = GUEST
        try:
            nhl19_server.send_message(request)
            (writer, frame), = nhl19_server._pending_notes
            self.assertIs(writer, self.writers[HOST.id])
            message = decode_struct(frame.payload)[0]
            self.assertEqual(message['PYLD'][1], request)
            self.assertEqual((message['SRCE'][1][2], message['USER'][1]['NAME'][1]), (GUEST.id, 'Guest'))
            nhl19_server._pending_notes.clear()
            nhl19_server.base.asking = Account(5, 5, 'Stranger')  # not in that match
            nhl19_server.send_message(request)
            self.assertFalse(nhl19_server._pending_notes)
        finally:
            nhl19_server.base.asking = None
            nhl19_server._pending_notes.clear()

    def test_host_closes_the_match_to_others(self):
        """Only the masked settings change; the game waits until open-to-others (0xf) is off."""
        self.pair()
        game = next(iter(games.GAMES.values()))
        game.gset = 265268
        request = on_the_wire(Struct(GID=(INT, game.gid), GSET=(INT, 0), GSTM=(INT, 0xf)))
        _, notes = nhl19_server.game_handle(games.SET_GAME_SETTINGS, request, HOST, self.writers[HOST.id], '127.0.0.2',
                                            lambda *_: None)
        self.assertEqual(game.gset, 265268 & ~0xf)
        self.assertEqual([decode_struct(frame.payload)[0]['ATTR'][1] for _, frame in notes], [game.gset] * 2)

    def test_minimum_players_are_listed_for_online_versus(self):
        """Read the way the game does (0x25527a6): without type 23 the host never starts the match."""
        rules = nhl19_server.base.CLIENT_CONFIG['ONLINEGAMETYPE_MINIMUMUSER_GAMEREQUIREMENTS'].split('|')
        kind, rest = rules[0].split(':')
        flag, rest = rest.split('-')
        players, extra = rest.split('~')
        self.assertEqual((kind, flag, players, extra), ('23', '0', '2,2;1,1', '0;0'))
        self.assertTrue(all(len(rule) < 0x3e for rule in rules))  # the game's buffer for one

    def test_onboarding_settings_are_there(self):
        """The game treats a missing one as an error while it sets up the match (0x1167f20)."""
        config = nhl19_server.base.CLIENT_CONFIG
        self.assertEqual(config['ONBOARDING_SETTINGS_ENABLED_VERSUS_CASUAL'], '0')
        self.assertIn('ONBOARDING_SETTINGS_ENABLED_VERSUS_UNRANKED', config)

    def test_host_can_write_the_welcome_texts(self):
        texts = dict(nhl19_server.OPT_IN_TEXTS)
        try:
            nhl19_server.set_welcome('  Welcome to\n Friday hockey \u00e9  ', '')
            sent = dict(decode_struct(nhl19_server.opt_in_legal_text(None))[0]['KLSM'][1][2])
            self.assertEqual(sent['LOCALIZATION_KEY_BOX_TEXT'], 'Welcome to Friday hockey \u00e9')
            self.assertEqual(sent['LOCALIZATION_KEY_HOVER_TEXT'], texts['LOCALIZATION_KEY_HOVER_TEXT'])
            nhl19_server.set_welcome('x' * 5000)
            self.assertEqual(len(nhl19_server.OPT_IN_TEXTS['LOCALIZATION_KEY_BOX_TEXT']), 400)
        finally:
            nhl19_server.OPT_IN_TEXTS.update(texts)

    def test_each_player_sees_the_welcome_screen(self):
        status = lambda: decode_struct(nhl19_server.opt_in_status(None))[0]['STTS'][1]
        try:
            nhl19_server.base.asking = HOST
            nhl19_server.opt_in_set_status(Struct(STTS=(INT, 1)))
            self.assertEqual(status(), 1)
            nhl19_server.base.asking = GUEST
            self.assertEqual(status(), 0)
        finally:
            nhl19_server.base.asking = None
            nhl19_server._opt_in.clear()

    def test_a_match_report_is_answered_with_the_result(self):
        """The host's game waits for it on a black screen after the match."""
        self.pair()
        game = next(iter(games.GAMES.values()))
        request = on_the_wire(Struct(FNSH=(INT, 0), RPRT=(STRUCT, Struct(GRID=(INT, game.gsid)))))
        nhl19_server._pending_notes.clear()
        nhl19_server.base.asking = HOST
        try:
            self.assertEqual(nhl19_server.submit_game_report(request), b'')
            notes = list(nhl19_server._pending_notes)
            self.assertEqual({id(w) for w, _ in notes}, {id(self.writers[HOST.id]), id(self.writers[GUEST.id])})
            self.assertEqual((notes[0][1].component, notes[0][1].command), (0x1c, 0x72))
            result = decode_struct(notes[0][1].payload)[0]
            self.assertEqual((result['EROR'][1], result['FNL'][1], result['GRID'][1]), (0, 1, game.gsid))
        finally:
            nhl19_server.base.asking = None
            nhl19_server._pending_notes.clear()

    def test_only_the_same_search_matches(self):
        self.assertEqual(self.pair(scenario='another'), {})
        self.assertEqual(len(games.SEARCHES), 2)
        self.setUp()
        self.assertEqual(self.pair(version='1.61'), {})
        self.setUp()
        self.assertEqual(self.pair(SA_GAMEATTRIBUTE_ROSTERCRC='another'), {})
        self.assertTrue(any('different roster' in line for line in self.lines))
        self.setUp()
        self.assertEqual(len(self.pair(SA_TEAM_ID='4')), 2)  # another team is no reason

    def test_a_threes_match_has_all_five_rules_and_versus_none(self):
        names = ['NHL_Stipulation' + n for n in ('Type', 'PeriodLength', 'GoalLimit', 'WinByTwo', 'MoneyPucks')]
        for number, (mode, kind) in enumerate((('18', '0'), ('19', '1'), ('23', None))):
            players = [Account(1000000010 + 2 * number + i, 400 + 2 * number + i, f'P{number}{i}') for i in (0, 1)]
            for i, player in enumerate(players):
                self.writers[player.id] = Writer()
                ip = f'192.168.2.{10 * number + i + 1}'
                _, notes = self.send(games.START_MATCHMAKING_SCENARIO,
                                     search(ip, scenario=f's{mode}', SA_GAMEATTRIBUTE_GAMEMODE=mode), player, ip)
            found = self.setups(notes)
            attributes = dict(next(iter(found.values()))['GAME'][1]['ATTR'][1][2])
            self.assertEqual([attributes.get(n) for n in names],
                             [kind, '2', '5', '0', '1'] if kind else [None] * 5, mode)

    def test_a_shootout_has_its_rules_and_meets_no_versus_player(self):
        shootout = dict(scenario='online_shootout_competitive', SA_GAMEATTRIBUTE_GAMEMODE='25',
                        SA_GAMEATTRIBUTE_SHOOTOUTRULES='1', SA_GAMEATTRIBUTE_SHOOTOUTSHOTS='5')
        self.assertEqual(self.pair(**shootout), {})  # the first player searches for Online Versus
        third = Account(1000000003, 333, 'Third')
        self.writers[third.id] = Writer()
        _, notes = self.send(games.START_MATCHMAKING_SCENARIO, search('192.168.1.12', **shootout), third, '192.168.1.12')
        found = self.setups(notes)
        self.assertEqual(set(found), {id(self.writers[GUEST.id]), id(self.writers[third.id])})
        attributes = dict(next(iter(found.values()))['GAME'][1]['ATTR'][1][2])
        self.assertEqual((attributes['NHL_GameType'], attributes['NHL_ShootoutRules'],
                          attributes['NHL_ShootoutShotsPerRound']), ('25', '1', '5'))

    def test_the_players_own_game_is_the_template(self):
        self.send(games.CREATE_GAME, create('192.168.1.10', 6), HOST, '192.168.1.10')
        game = next(iter(self.pair().values()))['GAME'][1]
        self.assertEqual((game['MCAP'][1], game['GSET'][1], game['GTYP'][1]), (6, 265268, 'report'))
        self.assertEqual(dict(game['ATTR'][1][2])['Mode'], '7')
        self.assertEqual(len(games.GAMES), 1)

    def test_a_layout_not_known_is_refused_with_a_reason(self):
        with self.assertRaises(games.GameError):
            self.send(games.START_MATCHMAKING_SCENARIO,
                      Struct(SCNA=(MAP, None), CMGD=(STRUCT, Struct(PNET=(UNION, address('10.0.0.1'))))), HOST, '10.0.0.1')
        self.assertTrue(any('refused' in line for line in self.lines))


class Census(unittest.TestCase):
    def test_answer_has_the_records_the_hub_reads(self):
        # Online Versus reads the GameManager and the Clubs census; without the second one its
        # hub stopped with "Failed to retrieve data".
        answer, _ = decode_struct(nhl19_server.census_data())
        ids = [item['TDF'][1][1] for item in answer['TDFL'][1][1]]
        # The game stops reading at the GameManager census, so the Clubs one comes first.
        self.assertLess(ids.index(0xf91051a8), ids.index(0x558ce4ac))
        # The game's reader knows no wire type 11, and loses everything after one.
        for data in (nhl19_server.census_data(), nhl19_server.census_updates(None)):
            for tag in ('CNP', 'NTMT', 'RTMT'):
                self.assertEqual(decode_struct(data)[0][tag][0], INT)
        clubs = next(item['TDF'][1][2] for item in answer['TDFL'][1][1] if item['TDF'][1][1] == 0xf91051a8)
        self.assertEqual(set(clubs), {'OCM', 'TCM', 'TNC', 'TOC'})


class Roster(unittest.TestCase):
    def test_check_code_comes_from_the_save(self):
        code = 'Ab1' * 18
        with tempfile.TemporaryDirectory() as save:
            self.assertIsNone(nhl19_server.use_roster(save))
            self.assertNotIn('roster_h2h_crc', nhl19_server.base.CLIENT_CONFIG)
            with open(os.path.join(save, 'DATA'), 'wb') as f:
                f.write(b'\0binary\xff{\n"IsBackup":false\n}\0{\n"CRCValue":"' + code.encode() + b'"\n}')
            self.assertEqual(nhl19_server.use_roster(save), code)
        config = decode_struct(nhl19_server.base.client_config_reply(None))[0]['CONF'][1][2]
        self.assertEqual(dict(config)['roster_h2h_crc'], code)
        self.assertEqual(dict(config)['tuner_h2h_crc'], '0')


class Groups(unittest.TestCase):
    """The pre-game screen's group, as NHL 19 asked for it on 2026-12-29."""

    def setUp(self):
        games.GAMES.clear(); games.SEARCHES.clear(); nhl19_server.GROUPS.clear()
        self.log, self.writer = [], Writer()

    def call(self, command, request, wire=True):
        return games.handle(command, on_the_wire(request) if wire else request, HOST, self.writer, '192.168.1.2', self.log.append)

    def open_group(self):
        return self.call(0x2d, Struct(
            CMGD=(STRUCT, Struct(GGTY=(INT, 1), GVER=(STRING, 'NHL19_1.60'), PNET=(UNION, address('192.168.1.2')))),
            GMCD=(STRUCT, Struct(ATTR=(MAP, (STRING, STRING, [('', 'OnlineGameSetup_1')])), GSET=(INT, 34847),
                                 NTOP=(INT, 255), PMAX=(INT, 0), PMIN=(INT, 1), PRES=(INT, 0), VOIP=(INT, 2))),
            PGID=(STRING, '1000000001_0')))

    def test_group_opens_beside_a_match(self):
        reply, notes = self.open_group()
        gid = decode_struct(reply)[0]['GID'][1]
        setup = decode_struct(next(f for _, f in notes if f.command == games.NOTIFY_GAME_SETUP).payload)[0]
        data = setup['GAME'][1]
        self.assertEqual((data['GID'][1], data['GGTY'][1], data['NTOP'][1]), (gid, 1, 255))
        self.assertEqual(data['PGID'][1], '1000000001_0')
        self.assertEqual(data['ATTR'][1][2], [('', 'OnlineGameSetup_1'), ('GameMode', 'OnlineGameSetup_1')])
        self.assertEqual([p['PID'][1] for p in setup['PROS'][1][1]], [HOST.id])
        self.assertFalse(games.GAMES)
        self.call(games.START_MATCHMAKING_SCENARIO, search('192.168.1.2'), wire=False)
        self.assertIn(gid, nhl19_server.GROUPS)  # a search leaves the group open

    def test_group_closes_when_asked_or_disconnected(self):
        gid = decode_struct(self.open_group()[0])[0]['GID'][1]
        self.call(games.REMOVE_PLAYER, Struct(GID=(INT, gid), PID=(INT, HOST.id), REAS=(INT, 7)))
        self.assertFalse(nhl19_server.GROUPS)
        self.assertEqual(self.call(0xb1, Struct(CGID=(INT, gid), CHNG=(INT, 2))), (b'', []))  # said after leaving
        self.open_group()
        games.leave(HOST.id, self.log.append, writer=self.writer)
        self.assertFalse(nhl19_server.GROUPS)

    def test_player_settings_come_back(self):
        gid = decode_struct(self.open_group()[0])[0]['GID'][1]
        values = [('controllersinfo', '0,0,1,3093014369359381157,0,0,1,0,-1,0')]
        _, notes = self.call(0x8, Struct(ATTR=(MAP, (STRING, STRING, values)), GID=(INT, gid), PID=(INT, HOST.id)))
        self.assertEqual([f.command for _, f in notes], [0x5a])
        told = decode_struct(notes[0][1].payload)[0]
        self.assertEqual((told['PID'][1], told['ATTR'][1][2]), (HOST.id, values))
        group = nhl19_server.GROUPS[gid]
        self.assertEqual(group.host.replicated(group)['PATT'][1][2], values)

    def test_lobby_message_is_answered(self):
        reply = nhl19_server.send_message(Struct(TYPE=(INT, 1785950833), ATTR=(MAP, (INT, STRING, [(65282, '19~0')]))))
        self.assertIn('MGID', decode_struct(reply)[0])

    def test_only_threes_goes_on_in_the_lobby_after_the_two_have_met(self):
        for mode, wanted in ((1, 0), (2, 0), (18, 1), (19, 1)):
            rules = decode_struct(nhl19_server.online_game_setup_config(Struct(GSGT=(INT, mode))))[0]
            self.assertEqual((rules['OPME'][1], rules['OUGS'][1]), (wanted, wanted), mode)

    def test_rules_have_seats(self):
        rules = decode_struct(nhl19_server.online_game_setup_config(Struct(GSGT=(INT, 1))))[0]
        self.assertEqual(rules['OMCO'][1], 2)
        self.assertEqual([kind for kind, _ in rules['OGCM'][1][2]], [0, 2])

    def test_which_game_types_the_lobby_offers(self):
        """The game's own check (eboot 0x258c550) on our rules: players are (PC, side, ready)."""
        rules = decode_struct(nhl19_server.online_game_setup_config(Struct(GSGT=(INT, 1))))[0]

        def offered(*players):
            counted = [(pc, side) for pc, side, ready in players if side in (0, 1) and (ready or not rules['ORDR'][1])]
            sides = [sum(side == s for _, side in counted) for s in (0, 1)]
            result = []
            for kind, needs in rules['OGCM'][1][2]:
                if len({pc for pc, _ in counted}) < needs['GMCL'][1] or sum(sides) < needs['GMCO'][1]:
                    continue
                if (min(sides) == 0) if needs['GISS'][1] else (min(sides) > 0):
                    result.append(kind)
            return result

        self.assertEqual(offered((0, -1, False)), [])  # no side picked yet
        self.assertEqual(offered((0, 0, False)), [nhl19_server.MATCHMAKING])
        self.assertEqual(offered((0, 0, False), (1, 1, False)), [nhl19_server.PLAY_FRIENDS])

    def test_a_side_has_a_leader(self):
        """The game's own rule (eboot 0x259bf40): without one the lobby shows no team options and no ready."""
        rules = decode_struct(nhl19_server.online_game_setup_config(Struct(GSGT=(INT, 1))))[0]
        required_users = []  # the lobby's 'requiredusers' attribute, which this server never fills

        def leader(side, *players):
            able = [(joined, name) for name, its_side, joined in players
                    if its_side == side and (name in required_users or not rules['OTMR'][1])]
            return min(able)[1] if able else None

        self.assertEqual(leader(0, ('one', 0, 0)), 'one')
        self.assertEqual(leader(1, ('one', 0, 0), ('two', 1, 1)), 'two')

    def test_the_search_is_told_its_match_type(self):
        reply = decode_struct(nhl19_server.matchmaking_game_type(Struct(MGCT=(INT, 1), MGGS=(INT, 1))))[0]
        self.assertEqual((reply['MGCT'][1], reply['MGGT'][1]), (1, nhl19_server.MATCHMAKING_GAME_TYPE))

    def test_recent_games_and_leaderboards_are_refused_not_empty(self):
        for request in ((0x1c, 7), (0x1c, 8), (7, 0x11)):
            with self.assertRaises(nhl19_server.base.Refused):
                nhl19_server.base.HANDLERS[request](Struct())

    def test_online_shootout_has_its_own_match_type(self):
        reply = decode_struct(nhl19_server.matchmaking_game_type(Struct(MGCT=(INT, 1), MGGS=(INT, 2))))[0]
        self.assertEqual(reply['MGGT'][1], 'ONLINE_SHOOTOUT_COMPETITIVE')

    def test_threes_has_its_own_match_type(self):
        for mode, kind in ((18, 'GM3ON3_TIMEDPERIODS_OTP'), (19, 'GM3ON3_RACEGOALS_OTP')):
            reply = decode_struct(nhl19_server.matchmaking_game_type(Struct(MGCT=(INT, 1), MGGS=(INT, mode))))[0]
            self.assertEqual(reply['MGGT'][1], kind)

    def test_a_found_match_has_its_settings(self):
        config = dict(decode_struct(nhl19_server.base.client_config_reply(None))[0]['CONF'][1][2])
        samples = (int(config['NETWORK_LATENCY_RECENT_STATS_SPAN_SECONDS']) * 1000
                   // int(config['NETWORK_STATISTIC_COLLECTION_MS_FREQUENCY']))  # 0 or missing: the game crashes
        self.assertGreater(samples, 0)
        self.assertIn('ONLINEGAMETYPE_MINIMUMUSER_GAMEREQUIREMENTS', config)

    def test_the_game_can_read_the_qos_settings(self):
        """Wire type 11 (TIME) is one the game's reader does not take: all after it would be lost."""
        def types(value):
            for kind, item in value.values():
                yield kind
                if hasattr(item, 'values'):
                    yield from types(item)

        settings = decode_struct(nhl19_server.preauth_reply(Struct()))[0]['QOSS'][1]
        self.assertNotIn(11, set(types(settings)))
        self.assertEqual(settings['QCNF'][1]['QCP'][1], nhl19_server.COORDINATOR_PORT)
        self.assertEqual(list(settings), sorted(settings))


if __name__ == '__main__':
    unittest.main()
