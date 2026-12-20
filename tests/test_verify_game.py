# SPDX-License-Identifier: GPL-2.0-or-later
"""Synthetic campaign fixtures safe to run without any retail game data."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import verify_game as v


def ncs(body):
    return b'NCS V1.0B' + struct.pack('>I', len(body) + 13) + body


def localized(text_id, length):
    # Single-field GFF containing one inline translation.
    payload = struct.pack('<5I', 17, text_id, 1, 0, length) + b'A'
    header = struct.pack('<8s12I', b'DLG V3.2', 56, 1, 68, 1, 80, 1,
                         96, len(payload), 117, 0, 117, 0)
    return header + struct.pack('<6I16s', 0, 0, 1, 12, 0, 0, b'Text') + payload


class CampaignTests(unittest.TestCase):
    def test_literal_is_not_code(self):
        # Embedded bogus ACTION / jump bytes should never be interpreted.
        body = b'\x04\x05\0\x05\x05\x00\xff\xff\x01\x20\x00'
        instructions = v.decode_hooks(ncs(body), [])
        self.assertEqual(list(instructions), [13, 22])

    def test_bad_operands(self):
        for body in (b'\x05\0\0\x01\0', b'\x04\x05\0\x06a', b'\x25\0\0\0\0\x07\x20\0',
                     b'\x0b\x24\0', b'\x2c\x10' + bytes(8), b'\xff\0'):
            with self.subTest(body=body), self.assertRaises(ValueError):
                v.decode_hooks(ncs(body), ['one'])

    def test_relative_branch(self):
        body = b'\x0b\x24\0\x04\x25\x00\xff\xff\xff\xfc\x20\0'
        self.assertEqual(v.decode_hooks(ncs(body), [])[17], (37, 13))

    def test_tlk_and_inline_string(self):
        self.assertEqual(v.rows_of(localized(20, 1), v.DLG, 21)[0]['text'], 20)
        for record in (localized(21, 1), localized(0, 2), localized(0, 0)):
            with self.assertRaises(ValueError):
                v.rows_of(record, v.DLG, 21)

    def test_dialogue_cycle_and_disconnected_bad_link(self):
        rows = [{'entrylist': (1, 2), 'replylist': (3,), 'startinglist': (4,)},
                {'replieslist': (4,)}, {'replieslist': ()}, {'entrieslist': (4,)},
                {'index': 0}, {'index': 1}]
        self.assertEqual(v.dialogue_graph(rows), ({(0, 0), (1, 0)}, 3))
        rows[2]['replieslist'] = (5,)
        with self.assertRaisesRegex(ValueError, 'Invalid dialogue node link'):
            v.dialogue_graph(rows)

    def test_templates_and_destination_tags(self):
        scan = v.Campaign({'a', 'b'}, {('door', 2042)}, 1, ['StartNewModule'])
        scan.check_area('a', [{'door list': (1,)}, {'templateresref': 'door', 'linkedto': 'entry',
                         'linkedtomodule': 'b', 'linkedtoflags': 1}], {})
        scan.check_area('b', [{'door list': (1,)}, {'templateresref': 'door', 'tag': 'entry'}], {})
        scan.check_script('b', ncs(b'\x04\x05\0\x01a\x05\0\0\0\x01\x20\0'))
        result = scan.result(details=True)
        self.assertEqual(result['unresolved'], [])
        self.assertEqual(result['counts']['area_transitions'], 1)
        self.assertEqual(result['counts']['script_transitions'], 1)

    def test_script_literals_are_reviewed_separately(self):
        scan = v.Campaign({'a'}, {}, 1, ['StartNewModule'])
        scan.check_script('a', ncs(b'\x04\x05\0\x01b\x05\0\0\0\x01\x20\0'))
        self.assertEqual(scan.result()['unresolved_by_type'], {'module_literals': 1})
        self.assertEqual(scan.result()['counts']['script_transitions'], 1)

    def test_bad_area_tag_or_instance_template(self):
        scan = v.Campaign({'a'}, {('door', 2042)}, 1, [])
        rows = [{'door list': (1,)}, {'templateresref': 'door', 'linkedto': 'absent',
                                      'linkedtomodule': 'a', 'linkedtoflags': 1}]
        scan.check_area('a', rows, {})
        with self.assertRaisesRegex(ValueError, 'Unresolved area transition'):
            scan.result()
        rows[1]['templateresref'] = 'missing'
        with self.assertRaisesRegex(ValueError, 'Missing instance template'):
            scan.check_area('a', rows, {})

    def test_journal_stage(self):
        scan = v.Campaign({'a'}, {}, 1, ['AddJournalQuestEntry'])
        body = b'\x04\x03\x00\x00\x00\x02\x04\x05\0\x01X\x05\0\0\0\x02\x20\0'
        scan.check_script('a', ncs(body))
        scan.stages['x'] = {1}
        with self.assertRaisesRegex(ValueError, 'Unknown journal entry'):
            scan.result()
        scan.stages['x'].add(2)
        self.assertEqual(scan.result()['counts']['script_journal_updates'], 1)

    def test_walkmesh_rejects_bad_vertex_index(self):
        wok = bytearray(188)
        struct.pack_into('<8sI', wok, 0, b'BWM V1.0', 1)
        struct.pack_into('<5I', wok, 72, 3, 136, 1, 172, 184)
        struct.pack_into('<3I', wok, 172, 0, 1, 2)
        self.assertEqual(v.walkmesh(wok), 1)
        struct.pack_into('<I', wok, 180, 3)
        with self.assertRaisesRegex(ValueError, 'face index'):
            v.walkmesh(wok)

    def test_room_coordinates(self):
        self.assertEqual(v.layout(b'roomcount 1\n Room_01 0 1 -1.2\n'), ['room_01'])
        for record in (b'roomcount 1\n', b'roomcount 1\na 0 NaN 0', b'roomcount 1\na 0 0'):
            with self.assertRaises(ValueError):
                v.layout(record)


if __name__ == '__main__':
    unittest.main()
