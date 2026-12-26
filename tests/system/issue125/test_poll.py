import unittest
from unittest.mock import Mock

from poll import classify, narrow, select


class TestPolling(unittest.TestCase):
    def test_normal_and_stalled_return(self):
        activity = [6 * i for i in range(14)]
        self.assertEqual(classify(activity, True), 'quiet')
        self.assertIsNone(classify(activity, False))
        self.assertIsNone(classify([100000] * 14, True))

    def test_bursty_reads(self):
        self.assertEqual(classify([80000 * i for i in range(14)], True), 'polling')
        self.assertEqual(classify([0, 100000] + [100000 + i * 6 for i in range(12)], True), 'quiet')

    def test_selection(self):
        groups = {'init': ['System:System.Setup:A', 'System:System.Setup:B']}
        self.assertEqual(select(groups, 'baseline'), [])
        self.assertEqual(select(groups, 'init:0:1+System:System.Setup:B'), groups['init'])
        with self.assertRaises(ValueError):
            select(groups, 'init:0:3')

    def test_confirms_single_removal_and_restored_baseline(self):
        run = Mock(side_effect=lambda files: 'quiet' if 'b' in files else 'polling')
        narrow(run, ['a', 'b', 'c'])
        self.assertEqual([call.args[0] for call in run.call_args_list[-2:]], [['b'], []])

    def test_no_false_single_when_both_halves_poll(self):
        run = Mock(side_effect=['polling', 'quiet', 'polling', 'polling'])
        narrow(run, ['a', 'b'])
        self.assertEqual(run.call_count, 4)
