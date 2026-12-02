#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate golden compatibility data from the Veusz reference implementation.

Usage:
    QT_QPA_PLATFORM=offscreen python make_golden.py <veusz-source-dir> <out-dir>

For every example document bundled with Veusz (<veusz>/examples/*.vsz)
this loads the document with Veusz itself and writes to <out-dir>:

  <name>.vsz          a copy of the example document
  <name>.save.txt     Veusz' Widget.getSaveText() of the widget tree
  <name>.values.txt   "path<TAB>repr(value)" for every setting of every
                      widget, resolved through references and stylesheets
  <name>.data.txt     the data part of Veusz' Document.saveToFile(): linked
                      files, datasets, dataset tags and custom definitions

Examples that Veusz cannot load without running unsafe code are skipped.
Feusz' tests (tests/core/test_golden.cpp) load each copy, save it and
resolve its settings, and compare the results with these files.

Only Veusz' own bundled examples are used, so the data can be published
(see docs/plan, D19).
"""

import glob
import io
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from extract_veusz_spec import _install_stubs  # noqa: E402


def setting_values(widget, out):
    from veusz import utils

    def walk(settings, prefix):
        for item in settings.getList():
            if getattr(item, 'issettings', False):
                # the stylesheet is checked through the widgets using it
                if item.name != 'StyleSheet':
                    walk(item, prefix + item.name + '/')
                continue
            if item.hidden or type(item).__name__ == 'SettingBackwardCompat':
                continue
            try:
                val = utils.rrepr(item.val)
            except Exception as e:  # unresolvable reference etc.
                val = '<error %s>' % type(e).__name__
            out.append('%s\t%s' % (prefix + item.name, val))

    path = widget.path
    walk(widget.settings, (path if path != '/' else '') + '/')
    for c in widget.children:
        setting_values(c, out)


class _NamedStringIO(io.StringIO):
    """A stream that Veusz treats as a file, so that linked files are
    saved relative to its directory (no local absolute paths)."""

    def __init__(self, name):
        super().__init__()
        self.name = name


def data_text(doc, filename):
    # saveToFile() without the header, SetCompatLevel(), AddImportPath()
    # (a local absolute path) and the widget tree
    buf = _NamedStringIO(filename)
    doc.saveToFile(buf)
    text = buf.getvalue()
    tree = doc.basewidget.getSaveText()
    assert text.endswith(tree)
    text = text[:len(text) - len(tree)]
    marker = 'SetCompatLevel(%s)\n' % doc.compatlevel
    text = text[text.index(marker) + len(marker):]
    lines = text.splitlines(keepends=True)
    if lines and lines[0].startswith('AddImportPath('):
        lines = lines[1:]
    return ''.join(lines)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    veuszdir, outdir = (os.path.abspath(a) for a in sys.argv[1:])
    sys.path.insert(0, veuszdir)
    _install_stubs()

    import veusz.qtall as qt
    app = qt.QApplication.instance() or qt.QApplication([])  # noqa: F841
    import veusz.widgets  # noqa: F401
    import veusz.dataimport  # noqa: F401  (registers Import* commands)
    from veusz import document
    from veusz.document import loader

    os.makedirs(outdir, exist_ok=True)
    for old in glob.glob(os.path.join(outdir, '*')):
        os.remove(old)

    done, skipped = [], []
    for fname in sorted(glob.glob(os.path.join(veuszdir, 'examples', '*.vsz'))):
        name = os.path.splitext(os.path.basename(fname))[0]
        doc = document.Document()
        cwd = os.getcwd()
        os.chdir(os.path.dirname(fname))
        try:
            loader.loadDocument(doc, fname, mode='vsz',
                                callbackunsafe=lambda: False,
                                callbackimporterror=lambda *a: False)
        except Exception as e:
            skipped.append('%s (%s)' % (name, type(e).__name__))
            continue
        finally:
            os.chdir(cwd)

        shutil.copyfile(fname, os.path.join(outdir, name + '.vsz'))
        with open(os.path.join(outdir, name + '.save.txt'), 'w',
                  encoding='utf-8', newline='\n') as f:
            f.write('SetCompatLevel(%d)\n' % doc.compatlevel)
            f.write(doc.basewidget.getSaveText())
        with open(os.path.join(outdir, name + '.data.txt'), 'w',
                  encoding='utf-8', newline='\n') as f:
            f.write(data_text(doc, fname))
        values = []
        setting_values(doc.basewidget, values)
        with open(os.path.join(outdir, name + '.values.txt'), 'w',
                  encoding='utf-8', newline='\n') as f:
            f.write('\n'.join(values) + '\n')
        done.append(name)

    print('golden data for %d examples, skipped %d: %s' % (
        len(done), len(skipped), ', '.join(skipped)))


if __name__ == '__main__':
    main()
