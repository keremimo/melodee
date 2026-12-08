#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Make the site (GitHub Pages):

  index.html                        redirect to the installer (the old URL keeps working)
  firmware/melodee-VER.fwsc         the package, both cores (+ LICENSE, LICENSING.md, LICENSES/: the
                                    packages hold JieLi SDK files under Apache-2.0, see LICENSING.md)
  firmware/melodee-smk37[-elite|-mke]-VER.fwsc   the same release for the SMK-37 Pro, SMK-37 Elite and MKE-P37, when
                                    they lie beside the FM-1's package (release.json "models"): the installer
                                    offers a connected SMK-37 its own model's package
  firmware/melodee-nightly*.fwsc    next's development builds (nightly.json; publish_nightly.py), kept as published
  firmware/melodee-*-rc.*.fwsc      published release candidate (rc.json; publish_rc.py), kept as published
                                    (both with their SMK-37 packages beside them, melodee-smk37[-elite|-mke]-nightly.fwsc
                                    and -X.Y.Z-rc.N: "models" in nightly.json and rc.json)
  firmware/<package>-mods.bin       a package's synth modules; an SMK-37 package's only its own (never melodee-mods.bin)
  firmware/melodee-card-VER.fwsc    the FM-1's m-card build (SD card support) of a release, nightly or candidate, when
                                    it lies beside the FM-1's package ("models" under "FM-1 m-card"), with its own
                                    -res.bin, -mods.bin and -convert.bin: the installer's m-card box installs it
  webapp/installer/index.html       index_pkg.html, self-contained (fm1pkg.js, fm1ota.js, metadata inlined)
  webapp/editor/index.html          editor.html (+ fukiai.ttf, FUKIAI-LICENSE.txt)
  webapp/manual/                    web/manual/ on a full publish (the stable manual: HTML and screenshots).
                                    Nightly and release-candidate updates leave it in place.
  src/                              not touched

  web/make_site.py build/melodee-X.Y.fwsc X.Y OUT_DIR

Packages must be made by tools/fm1pkg_make.py (Melodee's own loader, no vendor files).
Their identity is read from the package; the device must report it after installation.

Manual screenshots are generated into web/manual/ and are not stored in git. A full
publish and web/quick-host.sh run tools/manual_shots.py first — see BUILDING.md "Local site".
The figure names are the <img src> values in web/manual/index.html. A full publish checks
every one of them before it writes the output site, then replaces webapp/manual/ with the
manual page and those screenshots. Other PNGs and older version folders are removed; nightly/ is preserved. An
installer-only update does not read or replace the published manual.
"""
import json
import hashlib
import mboot
import html as html_escape
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BLOCKS, BLK, KEEP = 20, 0x30, 0x2F


def strip_module(src):
    """drop ES module import/export so the script can be inlined into index_pkg.html"""
    src = re.sub(r"^export\s+", "", src, flags=re.M)
    return re.sub(r"^import .*?;\n", "", src, flags=re.M)


def installer_module(name, exports):
    """Keep each ported module's private names and licence notices in its scope."""
    source = strip_module((HERE / "install" / name).read_text(encoding="utf-8"))
    names = ", ".join(exports)
    return f"\nconst {{{names}}} = (() => {{\n{source}\nreturn {{{names}}};\n}})();\n"


def converter_module():
    """web/convert/convert.mjs (Melodee 1.x's records -> 2.0's, in WebAssembly) in a scope of its own, with the module
    linker it imports (web/core/mod_link.mjs: its installModules is not fm1mods.js's)"""
    link = strip_module((HERE / "core" / "mod_link.mjs").read_text(encoding="utf-8"))
    conv = strip_module((HERE / "convert" / "convert.mjs").read_text(encoding="utf-8"))
    names = "legacyConverter, convertBundle, legacyIds, readBackupV1"
    return (f"\nconst {{{names}}} = (() => {{\nconst {{installModules}} = (() => {{\n{link}\nreturn {{installModules}};\n}})();\n"
            f"{conv}\nreturn {{{names}}};\n}})();\n")


def installer_libraries():
    lib = "\n".join(strip_module((HERE / name).read_text(encoding="utf-8"))
                    for name in ("fm1pkg.js", "fm1ota.js", "fm1backup.js", "fm1res.js", "fm1mods.js"))
    lib += converter_module()
    for source, exports in (
        ("progress.js", ["progressModel", "remaining", "afterFailure", "describeDevice", "planFor", "variantFor", "cardFor", "modelOf",
                         "MODELS"]),
        ("keepalive.js", ["hold", "busyElsewhere"]),
        ("transfer.js", ["SteadyUpdater"]),
        ("session.js", ["createInstallSession"]),
        ("leave.js", ["setupLeaving"]),
        ("conversion.js", ["prepareConversion", "writeConverted"]),
        ("fakefm1.js", ["fakeAccess"]),
    ):
        lib += installer_module(source, exports)
    return lib


def product_of(raw):
    """the package identity: one marker byte after each of the first 20 blocks (fm1pkg.js productOf)"""
    return "".join(chr((m - i - 1) & 0xFF) for i in range(BLOCKS) if (m := raw[i * BLK + KEEP]) != 0x7D)


def check_package(pkg):
    """the package's bytes and identity; refuses anything that is not a Melodee package"""
    raw = pkg.read_bytes()
    product = product_of(raw)
    if not re.fullmatch(r"(FM-1|SMK-37 Pro|SMK-37 Elite|MKE-P37)_9\d{2,4}", product):
        raise SystemExit(f"{pkg}: identity {product!r} is not a Melodee package (FM-1, SMK-37 Pro, SMK-37 Elite or MKE-P37, "
                         "_9 and two to four digits)")
    if b"FELUCCA-LOADER-1" not in raw:              # Melodee loader marker: never publish a package with vendor files
        raise SystemExit(f"{pkg}: no Melodee loader in it; the site ships only fm1pkg_make.py packages "
                         "(a package patched from an official one carries vendor files)")
    return raw, product


# The SMK-37 family (SMK37.md): a package per model, named as tools/build.py names them, beside the FM-1's.
# The FM-1's m-card build (SD card support, MELODEE_SD=1: melodee-card*.fwsc) is listed the same way under CARD_KEY:
# the FM-1's own identity, offered by the installer's m-card box (install/progress.js cardFor), with its own
# <package>-res.bin, -mods.bin and -convert.bin beside it (its SAMPLER differs from the standard build's).
CARD_KEY = "FM-1 m-card"
MODEL_STEMS = {"SMK-37 Pro": "melodee-smk37", "SMK-37 Elite": "melodee-smk37-elite", "MKE-P37": "melodee-smk37-mke",
               CARD_KEY: "melodee-card"}


def model_packages(pkg, product):
    """The other models' packages of the same build beside the FM-1's package pkg (melodee.fwsc: melodee-smk37.fwsc;
    melodee-X.Y.Z.fwsc: melodee-smk37-X.Y.Z.fwsc, -elite-, -mke-): model -> (path, bytes, identity). One that is not
    its model's package of this very version stops the publish: the installer hands it to that model."""
    pkg, found = Path(pkg), {}
    if not pkg.name.startswith("melodee") or "_" not in product:
        return found
    rest, version = pkg.name[len("melodee"):], product[product.index("_"):]
    for model, stem in MODEL_STEMS.items():
        path = pkg.with_name(stem + rest)
        if not path.is_file():
            continue
        raw, identity = check_package(path)
        want = ("FM-1" if model == CARD_KEY else model) + version
        if identity != want:
            raise SystemExit(f"{path}: identity {identity!r} is not this release's {model} package ({want})")
        if model == CARD_KEY and not all(path.with_name(f"{path.stem}-{k}.bin").is_file() for k in ("res", "mods")):
            continue                                # (not offered without its own resource region and synth modules
                                                    # beside it: the installer writes both after an FM-1's firmware)
        found[model] = (path, raw, identity)
    return found


def model_files(pkg, product, stem):
    """model_packages beside pkg, each with the name it is published under beside the site's STEM.fwsc (melodee-X:
    melodee-smk37-X, -elite-, -mke-; melodee-nightly: melodee-smk37-nightly, ...): model -> (path, bytes, identity,
    name), as a channel's files"""
    rest = stem[len("melodee"):]
    return {model: (path, raw, identity, f"{MODEL_STEMS[model]}{rest}.fwsc")
            for model, (path, raw, identity) in model_packages(pkg, product).items()}


def models_meta(found, names):
    """release.json's "models": each model's identity, package and checksum (install/progress.js variantFor)"""
    return {model: {"product": identity, "pkg": {"dual": "../../firmware/" + names[model]},
                    "sha256": {"dual": hashlib.sha256(raw).hexdigest()}}
            for model, (path, raw, identity) in found.items()}


def release_packages(out):
    """A published site's release version and dual-core package path."""
    out = Path(out)
    manifest = out / "firmware/release.json"
    if manifest.exists():
        release = json.loads(manifest.read_text())
    else:  # Existing sites predate the release manifest.
        html = (out / "webapp/installer/index.html").read_text()
        match = re.search(r"^const meta = (\{.*\});$", html, re.M)
        if not match:
            raise SystemExit("Pages installer has no release metadata")
        release = json.loads(match[1])
    return release["version"], {"dual": out / "firmware" / Path(release["pkg"]["dual"]).name}


def published(out, name):
    """a channel the site already carries (firmware/NAME.json), its packages where they are; None without one"""
    path = out / "firmware" / f"{name}.json"
    if not path.exists():
        return None
    spec = json.loads(path.read_text())
    if "dual" not in spec["pkg"]:
        return None
    spec["pkg"] = {"dual": str(out / "firmware" / Path(spec["pkg"]["dual"]).name)}
    return spec


def channel(spec, label, stem, branch):
    """Validate a dual-core development package and prepare installer metadata."""
    if not re.fullmatch(r"[0-9a-f]{40}", spec["commit"]):
        raise SystemExit(f"{label} commit must be a full Git SHA")
    if set(spec["pkg"]) != {"dual"}:
        raise SystemExit(f"{label} must offer dual-core firmware only")
    path = Path(spec["pkg"]["dual"])
    data, identity = check_package(path)
    if branch == "nightly" and identity != "FM-1_900":
        raise SystemExit("Nightly firmware must use development identity FM-1_900")
    files = {"dual": (path, data, identity, f"{stem}.fwsc")}
    meta = {"version": spec["version"], "product": identity, "branch": branch, "commit": spec["commit"],
            "builtAt": spec["builtAt"], "pkg": {"dual": "../../firmware/" + f"{stem}.fwsc"},
            "sha256": {"dual": hashlib.sha256(data).hexdigest()}}
    # the SMK-37 packages of the same build beside it (a nightly's are MODEL_900 too): offered to their models
    others = model_files(path, identity, stem)
    if others:
        meta["models"] = models_meta({m: f[:3] for m, f in others.items()}, {m: f[3] for m, f in others.items()})
    files.update(others)
    return files, meta


def release_history(out, current):
    """Offer validated stable dual-core packages, including historical releases."""
    releases = {current["version"]: current}
    fw = Path(out) / "firmware"
    for dual in fw.glob("melodee-*.fwsc"):
        match = re.fullmatch(r"melodee-(\d+\.\d+\.\d+)\.fwsc", dual.name)
        if not match or int(match[1].split(".")[0]) < 1 or match[1] == current["version"]:
            continue
        version = match[1]
        raw, product = check_package(dual)
        releases[version] = {"version": version, "product": product,
                             "pkg": {"dual": "../../firmware/" + dual.name},
                             "sha256": {"dual": hashlib.sha256(raw).hexdigest()}}
        others = model_packages(dual, product)      # (a release staged with its SMK-37 packages keeps offering them)
        if others:
            releases[version]["models"] = models_meta(others, {m: p.name for m, (p, _, _) in others.items()})
    return [current] + [releases[v] for v in sorted(releases, key=lambda v: tuple(map(int, v.split("."))), reverse=True)
                        if v != current["version"]]


def manual_figures(manual):
    """PNG names embedded in the manual, in order; each src is a file name beside index.html"""
    page = manual / "index.html"
    if not page.is_file():
        raise SystemExit(f"{page} is missing")
    names = []
    for name in re.findall(r'<img\b[^>]*\bsrc="([^"]*)"', page.read_text(encoding="utf-8")):
        if name in names:
            continue
        if not re.fullmatch(r"[A-Za-z0-9_.-]+\.png", name):
            raise SystemExit(f"{page}: screenshot src {name!r} must name a PNG beside the manual")
        names.append(name)
    return names


def require_manual(manual):
    """every embedded screenshot exists; called before a full publish writes the output site"""
    missing = [name for name in manual_figures(manual) if not (manual / name).is_file()]
    if missing:
        raise SystemExit(f"{manual}: {len(missing)} screenshot(s) missing: {', '.join(missing)}")


def publish_manual(src, dest, version=None, preserve_nightly=False):
    """Publish the guide and embedded screenshots, optionally retaining its nightly child."""
    embedded = set(manual_figures(src))
    keep = {p.name for p in src.iterdir()
            if p.is_file() and (p.suffix.lower() != ".png" or p.name in embedded)}
    dest.mkdir(parents=True, exist_ok=True)
    for old in list(dest.iterdir()):
        if preserve_nightly and old.name == "nightly" and old.is_dir():
            continue
        if old.name in keep:
            continue
        if old.is_dir():
            shutil.rmtree(old)
        else:
            old.unlink()
    for name in sorted(keep):
        shutil.copy(src / name, dest / name)
    if version is not None:
        page = dest / "index.html"
        text = page.read_text(encoding="utf-8").replace(
            '<span data-firmware-version>development source</span>',
            '<span data-firmware-version>' + html_escape.escape(version) + '</span>')
        # A nightly guide lives one level below the stable guide.
        if dest.name == "nightly":
            text = text.replace('href="../editor/"', 'href="../../editor/"').replace(
                'href="../installer/"', 'href="../../installer/"')
        page.write_text(text, encoding="utf-8")


def publish_resources(source, published):
    """the build's resource region (build/melodee-res.bin beside the package) as <package>-res.bin and its synth
    modules (build/melodee-mods.bin) as <package>-mods.bin: the installer writes them after the firmware (fm1res.js,
    fm1mods.js); a 2.0 build's converter for Melodee 1.x's records (build/melodee-convert.bin: web/convert/build.sh) as
    <package>-convert.bin (install/conversion.js)"""
    source = Path(source)
    for kind in ("res", "mods", "convert"):
        target = published.with_name(f"{published.stem}-{kind}.bin")
        for res in (source.with_name(f"{source.stem}-{kind}.bin"), source.with_name(f"melodee-{kind}.bin")):
            if res.exists():
                if res.resolve() != target.resolve():   # a channel re-read from the site is already in place
                    shutil.copy(res, target)
                break


def publish_model_resources(source, published):
    """an SMK-37 package's own files beside it (<package>-res.bin, -mods.bin, -convert.bin) as publish_resources
    publishes the FM-1's, never build/melodee-*.bin: those are whichever board was built last"""
    source = Path(source)
    for kind in ("res", "mods", "convert"):
        own, target = source.with_name(f"{source.stem}-{kind}.bin"), published.with_name(f"{published.stem}-{kind}.bin")
        if own.is_file() and own.resolve() != target.resolve():
            shutil.copy(own, target)


def main(pkg, version, out, nightly=None, installer_only=False, rc=None, manual=None):
    pkg, out = Path(pkg), Path(out)
    raw, product = check_package(pkg)
    major = re.match(r"(\d+)\.", version)
    if major and int(major.group(1)) >= 2 and not any(p.exists() for p in (pkg.with_name(f"{pkg.stem}-convert.bin"),
                                                                           pkg.with_name("melodee-convert.bin"))):
        # (without it the installer would put 2.0 on an FM-1 whose projects and sounds 2.0 cannot read)
        raise SystemExit("A 2.x package needs its converter beside it (build/melodee-convert.bin: web/convert/build.sh)")
    if nightly is None:
        nightly = published(out, "nightly")
    nightly_files, nightly_meta = channel(nightly, "nightly", "melodee-nightly", "nightly") if nightly else ({}, None)
    if rc is None:
        rc = published(out, "rc")
    rc_files, rc_meta = {}, None
    if rc:
        if not re.fullmatch(r"\d\.\d{1,2}\.\d-(rc|beta)\.\d+", rc["version"]):
            raise SystemExit("Release candidate version must be X.Y.Z-rc.N or X.Y.Z-beta.N")
        rc_files, rc_meta = channel(rc, "release candidate", f"melodee-{rc['version']}", "next")
    html = (HERE / "index_pkg.html").read_text(encoding="utf-8")
    lib = installer_libraries()
    v = re.sub(r'[^A-Za-z0-9.-]', '-', version)
    name = f"melodee-{v}.fwsc"
    release_meta = {"version": version, "product": product,
                    "pkg": {"dual": "../../firmware/" + name},
                    "sha256": {"dual": hashlib.sha256(raw).hexdigest()}}
    others = model_files(pkg, product, f"melodee-{v}")
    if others:
        release_meta["models"] = models_meta({m: f[:3] for m, f in others.items()}, {m: f[3] for m, f in others.items()})
    releases = release_history(out, release_meta)
    boot_files = mboot.checked_files()
    meta = json.dumps({**release_meta, "nightly": nightly_meta, "rc": rc_meta, "releases": releases, "boot": mboot.metadata()})
    for mark in ("/*LIB*/", "/*META*/{}", "/*INSTALLER_STYLE*/", "/*INSTALLER*/"):
        if html.count(mark) != 1:
            raise SystemExit(f"index_pkg.html must contain {mark} once; update make_site.py")
    html = html.replace("/*LIB*/", lib).replace("/*META*/{}", meta)
    html = html.replace("/*INSTALLER_STYLE*/", (HERE / "install/installer.css").read_text(encoding="utf-8"))
    html = html.replace("/*INSTALLER*/", "(() => {\n" + strip_module((HERE / "install/installer.js").read_text()) + "\n})();")
    inst, ed, man, fw = out / "webapp" / "installer", out / "webapp" / "editor", out / "webapp" / "manual", out / "firmware"
    man_src = Path(manual) if manual is not None else HERE / "manual"
    if not installer_only:
        require_manual(man_src)                     # before any write: a missing figure must leave the site untouched
    for d in (inst, ed, fw):
        d.mkdir(parents=True, exist_ok=True)
    (fw / "m-bootloader-1.2.fwsc").write_bytes(boot_files["fm1-uboot.fwsc"])
    (fw / "m-bootloader-1.2.boot").write_bytes(boot_files["fm1-uboot.boot"])
    (fw / "m-bootloader-LICENSE.txt").write_bytes(boot_files["LICENSE"])
    keep = {name, "melodee-nightly.fwsc"}
    keep.update(file[3] for file in nightly_files.values())
    keep.update(file[3] for file in rc_files.values())
    keep.update(Path(path).name for release in releases for path in release["pkg"].values())
    keep.update(Path(m["pkg"]["dual"]).name for release in releases for m in release.get("models", {}).values())
    for old in fw.glob("melodee-*.fwsc"):
        if old.name not in keep:
            old.unlink()
    (fw / "synth.json").unlink(missing_ok=True)
    retired_editor = out / "webapp" / "synth-editor"
    if retired_editor.exists():
        shutil.rmtree(retired_editor)
    (inst / "index.html").write_text(html, encoding="utf-8")
    if pkg.resolve() != (fw / name).resolve():
        shutil.copy(pkg, fw / name)
    publish_resources(pkg, fw / name)
    for model, (path, data, identity, filename) in others.items():
        if path.resolve() != (fw / filename).resolve():
            (fw / filename).write_bytes(data)
        publish_model_resources(path, fw / filename)
    (fw / "release.json").write_text(json.dumps(release_meta, indent=2) + "\n")
    (fw / "releases.json").write_text(json.dumps(releases, indent=2) + "\n")
    if nightly_meta:
        for key, (path, data, identity, filename) in nightly_files.items():
            (fw / filename).write_bytes(data)
            (publish_resources if key == "dual" else publish_model_resources)(Path(path), fw / filename)
        (fw / "nightly.json").write_text(json.dumps(nightly_meta, indent=2) + "\n")
    if rc_meta:
        for key, (path, data, identity, filename) in rc_files.items():
            (fw / filename).write_bytes(data)
            (publish_resources if key == "dual" else publish_model_resources)(Path(path), fw / filename)
        (fw / "rc.json").write_text(json.dumps(rc_meta, indent=2) + "\n")
    lic = HERE.parent / "LICENSES"                  # the packages hold JieLi SDK files (Apache-2.0): their
    (fw / "LICENSES").mkdir(exist_ok=True)          # licence travels next to it, with Melodee's own
    current = {f.name for f in lic.glob("*.txt")}
    for n in current:
        shutil.copy(lic / n, fw / "LICENSES" / n)
    # The index names every text in the folder, an earlier publish's too: the older releases the installer still
    # offers may hold code under a licence this tree no longer has (1.0.0 to 1.1.0: the Schwung tape delay, MIT).
    names = sorted(f.name for f in (fw / "LICENSES").glob("*.txt"))
    (fw / "LICENSES" / "index.html").write_text(    # the installer links this folder: Pages lists no folders
        '<!doctype html><meta charset="utf-8"><title>Melodee licences</title><h1>Licence texts</h1><ul>'
        + "".join(f'<li><a href="{n}">{n}</a>{"" if n in current else " (earlier releases)"}</li>' for n in names)
        + '</ul><p><a href="../LICENSING.md">LICENSING.md</a> · <a href="../LICENSE">LICENSE (GPL-3.0)</a></p>\n',
        encoding="utf-8")
    for doc in ("LICENSE", "LICENSING.md"):
        shutil.copy(HERE.parent / doc, fw / doc)
    if not installer_only:
        publish_manual(man_src, man, version, preserve_nightly=True)
        shutil.copy(HERE / "editor.html", ed / "index.html")
        for f in ("fukiai.ttf", "FUKIAI-LICENSE.txt", "fm1backup.js", "mel_file.js", "fm1pkg.js", "fm1ota.js"):
            if (HERE / f).exists():
                shutil.copy(HERE / f, ed / f)
        (ed / "install").mkdir(exist_ok=True)
        for f in ("transfer.js", "keepalive.js", "progress.js", "fakefm1.js", "installer.css", "conversion.js"):
            shutil.copy(HERE / "install" / f, ed / "install" / f)
        # Melodee 1.x's files opened on 2.0 (Restore, Open project file): the converter's page code and, beside the
        # page, this package's converter files (none for a 1.x package: a 1.x file there is refused as before)
        for sub, names in (("convert", ("convert.mjs", "mel_legacy.mjs")), ("core", ("mod_link.mjs",))):
            (ed / sub).mkdir(exist_ok=True)
            for f in names:
                shutil.copy(HERE / sub / f, ed / sub / f)
        conv = next((c for c in (pkg.with_name(f"{pkg.stem}-convert.bin"), pkg.with_name("melodee-convert.bin")) if c.exists()), None)
        if conv:
            shutil.copy(conv, ed / "melodee-convert.bin")
        else:
            (ed / "melodee-convert.bin").unlink(missing_ok=True)
        (out / "index.html").write_text(
            '<!doctype html><meta charset="utf-8"><title>Melodee</title>'
            '<meta http-equiv="refresh" content="0; url=webapp/installer/">'
            '<a href="webapp/installer/">Melodee installer</a>\n', encoding="utf-8")
    print(f"site: {out}: webapp/installer ({len(html)} B), webapp/editor, firmware/{name} ({len(raw)} B), {product}"
          + "".join(f", {identity}" for _, _, identity, _ in others.values()))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:4])
