# Third-party components and provenance

Feusz as a whole is licensed under GPL-3.0-or-later. This file records
material derived from other projects and third-party dependencies, with
their licenses. Update it whenever a dependency or derived asset is added.

## Derived from Veusz

| Item | Origin | License |
|---|---|---|
| `spec/veusz-4.2.1.json` | Generated from Veusz 4.2.1 (widget/setting names, defaults, descriptions) | GPL-2.0-or-later (Veusz), redistributed under GPL-3.0-or-later |
| Behavioural rules in `src/core` (path resolution, naming, setting validation, Python-repr formatting) | Reimplemented from Veusz `veusz/document`, `veusz/setting`, `veusz/utils` | GPL-2.0-or-later (Veusz), redistributed under GPL-3.0-or-later |

Veusz: Copyright © 2003-2025 Jeremy Sanders and contributors,
<https://github.com/veusz/veusz>.

## Build and runtime dependencies

| Dependency | Use | License |
|---|---|---|
| Qt 6 (Core, Gui, Widgets, Test) | Application framework | LGPL-3.0 (or commercial) |

Planned (not yet used): CPython (PSF-2.0), nanobind (BSD-3-Clause),
HDF5 (BSD-3-Clause-like). Veusz assets with separate licenses that may be
adopted later: `src/qtmml` (LGPL-2.1), `icons/kde_*.svg` (LGPL-2.1),
`src/nc_cntr` (matplotlib license; to be replaced).
