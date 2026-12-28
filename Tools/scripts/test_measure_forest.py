"""Trace checks independent of a native window and GPU."""

import unittest

from measure_forest import analyze, analyze_soak, distribution, scenarios


def frame(sample, update):
    return {"sample": str(sample), "pollAcquireNs": "1000000", "updateSubmitNs": str(update),
            "presentNs": "2000000", "graphicsSpanNs": "11000000"}


class ForestMeasurements(unittest.TestCase):
    def test_deadline_and_overlap(self):
        stats = analyze([frame(1, 30300000), frame(2, 30300001)], 2)
        self.assertEqual(stats["delivery"]["p50"], 33.3)
        self.assertEqual(stats["graphics"]["p95"], 11)
        self.assertEqual(stats["cpu"]["p50"], 30.3)
        self.assertEqual([x["frame"] for x in stats["outliers"]], [2])
        self.assertEqual(stats["outliers"][0]["largestHostInterval"], "update/submit")

    def test_invalid_traces(self):
        for rows in ([frame(1, 1)], [frame(2, 1), frame(1, 1)], [frame(1, 1), frame(2, -1)]):
            with self.assertRaises(ValueError):
                analyze(rows, 2)
        with self.assertRaises(ValueError):
            distribution([float("nan")])

    def test_soak_requires_budget_and_drain(self):
        sample = dict(seconds="1", frames="48", workingSet="120", gpuUsage="200", gpuBudget="500",
                      limit="300", active="165", pending="3", missed="0", peakUpload="220", drained="0")
        final = dict(sample, seconds="2", frames="96", pending="0", drained="1")
        self.assertEqual(analyze_soak([sample, final], 2)["gpuUsage"]["drained"], 200)
        with self.assertRaises(ValueError):
            analyze_soak([sample, final])
        for change in (dict(drained="0"), dict(missed="1"), dict(gpuUsage="301"), dict(pending="1"),
                       dict(gpuBudget="0"), dict(seconds="9")):
            with self.assertRaises(ValueError):
                analyze_soak([sample, final | change], 2)

    def test_nearest_rank_and_workloads(self):
        self.assertEqual(distribution(range(100, 0, -1)), dict(p50=50, p95=95, p99=99, worst=100))
        runs = {name: (samples, flags) for name, samples, flags in scenarios()}
        self.assertEqual([value for name, value in runs.items() if name.startswith("steady-")],
                         [(10000, ["--expedition"])] * 5)
        self.assertEqual(runs["tour"][0] + 30, 5401)
        for control, treatment, flag in [("tour", "serial-tour", "--serial-stream"),
                                         ("live", "frozen", "--freeze-stream"),
                                         ("indexed", "mesh", "--mesh"),
                                         ("indexed", "unculled", "--no-cull")]:
            count, flags = runs[control]
            self.assertEqual(runs[treatment], (count, flags + [flag]))


if __name__ == "__main__":
    unittest.main()
