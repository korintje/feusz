#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Record how Veusz reads and saves data commands (edge cases).

Usage:
    QT_QPA_PLATFORM=offscreen python make_data_cases.py <veusz-source-dir> <out-file>

Each case runs data commands (ImportString, SetData, ...) in Veusz and
records the data part of the saved document. tests/core/test_datasets.cpp
runs the same commands in Feusz and compares the saved text.

Output format, per case:
    === <name>
    <commands, one per line>
    ---
    <saved text>
"""

import io
import os
import sys

CASES = [
    ('errs', r"""ImportString('x,+- y,+,- z(text)', '1 0.1 2 0.2 -0.3 hello\n2 -0.2 3 0.1 0.4 "quoted str"\n3 0.3 4 0.1 0.1 abc')"""),
    ('auto', r"""ImportString('', '1 2 3\n4 5 6\n7 8')"""),
    ('skip', r"""ImportString('a,,b', '1 2 3\n4 5 6')"""),
    ('range', r"""ImportString('a[1:3]', '1 2 3\n4 5 6')"""),
    ('backtick', r"""ImportString('`my data` b', '1 2\n3 4')"""),
    ('bad', r"""ImportString('x', '1\nfoo\n3e400\n-inf\nnan\n1_000')"""),
    ('dates', r"""ImportString('d(date)', '2020-01-02T03:04:05.5\n2009-01-01\n12:30:00\nbad\n01/02/03')"""),
    ('guessdate', r"""ImportString('d', '2021-06-01 10:00:00\n2021-06-02 11:30:15.25')"""),
    ('blocks', r"""ImportString('x y', '1 2\n3 4\n\n5 6\nno\n7 8', useblocks=True)"""),
    ('descr', r"""ImportString('x', '1\n2\ndescriptor a b\n3 4\n5 6')"""),
    ('comments', r"""ImportString('x y', '# comment\n1 2 ; tail\n3 \\\n4\n! x\n')"""),
    ('textguess', r"""ImportString('t', 'abc\n1\n\'x y\'')"""),
    ('setdata', r"""SetData('s', [1, 2.5, 3], symerr=[0.1, -0.2, 0.3])
SetData('n', [1, 2], negerr=[0.1, 0.2], poserr=[-0.3, 0.4])"""),
    ('settext', r"""SetDataText('t', ['a', "it's", 'unié'])"""),
    ('rangeds', r"""SetDataRange('r', 5, (0, 1), symerr=(0.1, 0.2), linked=True)
SetDataRange('r2', 3, (1, 2))
SetDataRange('r1', 1, (4, 5), linked=True)"""),
    ('tags', r"""SetData('a', [1])
SetData('b', [2])
TagDatasets('t1', ['b', 'a'])
TagDatasets('t0', ['a'])"""),
    ('small', r"""SetData('v', [1e-310, 123456789.0, -0.0, 1.5e300])"""),
    ('replace', r"""ImportString('x y', '1 2')
SetDataText('x', ['a'])
TagDatasets('t', ['x', 'y'])
ImportString('y', '5')"""),
    ('set2d', r"""SetData2D('a', [[1, 2, 3], [4, 5, 6]])
SetData2D('b', [[1, 2], [3, 4]], xrange=(0, 1), yrange=[-1, 1.5])
SetData2D('c', [[1, 2], [3, 4]], xedge=[0, 1, 3], ycent=[1, 2])
SetData2D('d', [[1, 2], [3, 4]], xcent=[0.5, 1.5], yedge=[0, 0.25, 1])"""),
    ('import2d', r"""ImportString2D('m', 'xrange 1 2\nyrange 3 4\n1 2 3\n4 5 6\n')
ImportString2D(['p', 'q'], '1 2\n3 4\n\n# second\n5 6 7\n')
ImportString2D('r', 'xedge 0 1 5\nycent 2 1\n1 2\n3 4\n', invertrows=True)
ImportString2D('s', '1 2 3\n4 5 6', transpose=True, xrange=(0, 3))
ImportString2D('t', 'invertcols\n1 2 3\n4 5 6\n')"""),
    ('gridatedge', r"""ImportString2D('g', 'gridatedge\n1 2 4\n10 1 2 3\n20 4 5 6\n')"""),
]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.path.insert(0, os.path.abspath(sys.argv[1]))
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from extract_veusz_spec import _install_stubs
    _install_stubs()
    import veusz.qtall as qt
    app = qt.QApplication.instance() or qt.QApplication([])  # noqa: F841
    import veusz.widgets  # noqa: F401
    import veusz.dataimport  # noqa: F401
    from veusz import document

    with open(sys.argv[2], 'w', encoding='utf-8', newline='\n') as f:
        for name, cmds in CASES:
            doc = document.Document()
            ci = document.CommandInterface(doc)
            env = {k: getattr(ci, k) for k in (
                'ImportString', 'SetData', 'SetDataText', 'SetDataRange',
                'TagDatasets', 'SetData2D', 'ImportString2D')}
            exec(cmds, env)
            buf = io.StringIO()
            doc.saveToFile(buf)
            text = buf.getvalue()
            text = text[text.index('SetCompatLevel'):]
            text = text[text.index('\n') + 1:]
            text = text[:len(text) - len(doc.basewidget.getSaveText())]
            f.write('=== %s\n%s\n---\n%s' % (name, cmds, text))


if __name__ == '__main__':
    main()
