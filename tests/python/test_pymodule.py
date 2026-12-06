# SPDX-License-Identifier: GPL-3.0-or-later
"""`import feusz` from an ordinary Python (plan D4 ②, Phase B): a document
built with Veusz' commands, with an expression, saved, loaded and drawn."""

import os
import sys
import tempfile
import unittest

import feusz


class TestModule(unittest.TestCase):
    def make(self):
        doc = feusz.Document()
        doc.Add("page")
        doc.To("page1")
        doc.Add("graph")
        doc.To("graph1")
        doc.SetData("x", [1, 2, 3])
        doc.SetData("y", [1, 4, 9])
        doc.Add("xy", xData="x", yData="y")
        # (an expression: evaluated by the Python running this)
        doc.Add("function", function="x**2")
        return doc

    def test_commands(self):
        doc = self.make()
        self.assertEqual(doc.Get("/page1/graph1/xy1/xData"), "x")
        self.assertEqual(doc.GetData("y")[0].tolist() if hasattr(doc.GetData("y")[0], "tolist")
                         else list(doc.GetData("y")[0]), [1.0, 4.0, 9.0])
        self.assertEqual(doc.page_count, 1)
        with self.assertRaises(RuntimeError):
            doc.Set("/page1/graph1/nothing/x", 1)
        with self.assertRaises(AttributeError):
            doc.lowercase

    def test_drawing(self):
        doc = self.make()
        svg = doc.svg()
        self.assertIn("<svg", svg)
        self.assertGreater(svg.count("<path"), 5)
        self.assertEqual(doc._repr_svg_(), svg)
        self.assertTrue(doc.png(dpi=30).startswith(b"\x89PNG"))
        with tempfile.TemporaryDirectory() as tmp:
            for ext in ("png", "pdf", "svg", "emf"):
                path = os.path.join(tmp, "plot." + ext)
                doc.Export(path, dpi=30)
                self.assertGreater(os.path.getsize(path), 100, ext)
            with self.assertRaises(IndexError):
                doc.Export(os.path.join(tmp, "x.png"), page=3)

    def test_save_load(self):
        doc = self.make()
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "doc.vsz")
            doc.Save(path)
            back = feusz.Document(path)
            self.assertEqual(back.Get("/page1/graph1/function1/function"), "x**2")
            self.assertEqual(back.svg().count("<path"), doc.svg().count("<path"))


if __name__ == "__main__":
    unittest.main(verbosity=2, exit=True)
