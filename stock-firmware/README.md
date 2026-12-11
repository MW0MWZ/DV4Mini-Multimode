# Stock DV4mini firmware (archive copy)

This folder keeps an **unmodified archive copy of the DV4mini's original
firmware**.

> **It is hosted here only for archive purposes, and to help recover a
> stick to its factory firmware should that ever be needed.**

It is not part of DV4Mini-Multimode: it is not built, changed or covered by
this repository's GPL licence. Its copyright stays with its authors.

| | |
|---|---|
| File | `DV4mini_177.fw2` |
| Version | V01.77 (file dated 2017-03-05) |
| Source | [xreflector.net DV4mini firmware download](http://xreflector.net/Download/DV4mini/Firmware/inhalt.html) |
| Distributed as | `DV4mini_177.fw2.zip`, which holds only this file |
| SHA-256 of the `.fw2` | `80cb4f75122be862edef8e83615687e70874df33747ba27aef9538a9a13093bd` |
| SHA-256 of the `.zip` | `18ed1bd9b5cb11c9e0356a1e2838f4a7455b574ba8d89db6b4376381703a1976` |

The file is exactly as it comes out of the zip. Both checksums were checked
against the copy xreflector.net served on 2026-12-11. Where the original
download is still available, prefer it.

To go back to stock:

```sh
dv4flash flash DV4mini_177.fw2
```

Firmware credit: [xreflector.net](http://xreflector.net/).
