/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Charles Vestal
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Ported from keremimo/saadet web/install/flow.js and fm1pkg.js at f358c01. */

function ufwEntries(image) {
  const dec = (off, n) => {
    const b = image.slice(off, off + n);
    for (let i = 0, k = 0xFFFF; i < n; i++) { b[i] ^= k & 0xFF; k = ((k << 1) ^ (k & 0x8000 ? 0x1021 : 0)) & 0xFFFF; }
    return b;
  };
  const rd16 = (b, o) => b[o] | (b[o + 1] << 8);
  const rd32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
  const out = {};
  const n = Math.min(rd16(dec(0, 0x40), 8), 11);
  for (let i = 0; i < n; i++) {
    const e = dec(0x40 + i * 0x50, 0x50);
    out[rd16(e, 0)] = { off: rd32(e, 8), len: rd32(e, 12) };
  }
  return out;
}

// the bytes the device reads, for the bar. Step 1 (the running firmware): the UFW header, the loader's head twice,
// its body. Step 2 (the loader): the header, the chip-key check, the whole flash.bin (checked before anything is
// erased), then the app area again as it writes it, then res.bin (the resource region; none when the FM-1 has this
// build's already). A resume has step 2 only. Without a readable flash.bin entry the whole image stands for it.
export function progressModel(image, resume = false) {
  let ent = {};
  try { ent = ufwEntries(image); } catch (_) { /* not a UFW image */ }
  const fl = ent[0], ldr = ent[100], res = ent[101];
  const flen = fl && fl.len > 0x4000 && fl.len <= 0x100000 ? fl.len : image.length;
  const check = resume ? 0 : 0x400 + 0x400 + (ldr && ldr.len > 0x20 && ldr.len < image.length ? ldr.len - 0x20 : 0);
  const write = 0x400 + 0x20 + flen + Math.max(0, flen - 0x4000) + (res && res.len <= 0x15000 ? res.len + 0x200 : 0);
  const total = check + write;
  return {
    check, write, total,
    verify: (b) => (Math.min(b, check) / total) * 100,
    writing: (b) => Math.min(99, ((check + Math.min(b, write)) / total) * 100),
  };
}

// minutes and seconds left at the rate so far, or null while it is too early to say
export function remaining(done, total, ms) {
  if (done < total * 0.04 || ms < 3000) return null;
  return Math.max(0, Math.round(((total - done) / done) * ms / 1000));
}

// what a failure leaves: "safe" (nothing written), "paused" (in update mode: resume), "restart" (written; the FM-1
// did not come back as expected), "partial" (the firmware installed, m-bootloader not)
export function afterFailure(code, phase) {
  if (phase === "boot") return code === "noreturn" || code === "mismatch" ? "restart" : "partial";
  if (phase === "done") return "restart";
  if (phase === "staged") return code === "noreturn" || code === "mismatch" ? "restart" : "paused";
  return "safe";
}

// "FM-1_9010200" -> "1.2", "FM-1_9010203" -> "1.2.3" (fm1-base tools/build.py: the prefix, then XXYYZZ)
export function releaseVersion(product, prefix = "FM-1_9") {
  if (!product.startsWith(prefix)) return null;
  const m = /^(\d)(\d{1,2})(\d)$/.exec(product.slice(prefix.length));
  return m ? `${+m[1]}.${+m[2]}.${+m[3]}` : null;
}

// a connected FM-1, from its identity: { kind, version }
//   loader   in update mode: an install waits to be finished
//   this     the version this page installs
//   melodee   another Melodee release; dev: a development build (FM-1_900)
//   stock    M-VAVE's own firmware (version: "V16"); open: M-VAVE's Open firmware (must go back to stock first)
//   other    another firmware for the FM-1; model: not an FM-1
//   vendor   an SMK-37 in M-VAVE's own update mode ("ota-SMK-37 Elite_016"): M-VAVE's updater finishes that, never this
//            page (an SMK-37 resumes only into Melodee's loader, "ota-SMK-37 Elite_900", whose layout check keeps the
//            package on its model)
//   The model is the package's (FM-1_9.. an FM-1; SMK-37 Pro_9.. an SMK-37 Pro, SMK-37 Elite, MKE-P37): a package
//   goes only to exactly its model.
export function describeDevice(id, product) {
  if (!id) return { kind: "none" };
  if (/^ota-/i.test(id.model)) {
    const model = modelOf(id);
    return model === "FM-1" || id.text === `ota-${model}_900` ? { kind: "loader" } : { kind: "vendor", text: id.text };
  }
  if (id.open || /^FM1_(OFFICIAL_OPEN|COMMUNITY_\d+)$/.test(id.text)) return { kind: "open" };
  const model = (product || "FM-1_9").split("_")[0], prefix = model + "_9";
  if (id.model !== model) return { kind: "model", text: id.text };
  if (id.text === model + "_900") return { kind: "dev" };
  if (id.text === product) return { kind: "this", version: releaseVersion(product, prefix) };
  const v = releaseVersion(id.text, prefix);
  if (v) return { kind: "melodee", version: v };
  if (id.text.startsWith(model + "_0") && /^_0\d\d$/.test(id.text.slice(model.length)) && id.text !== model + "_099")
    return { kind: "stock", version: "V" + parseInt(id.text.slice(model.length + 1), 10) };
  return { kind: "other", text: id.text };
}

// The models Melodee has packages for: the FM-1, and the SMK-37 family (beta), each with a package of its own.
export const MODELS = ["FM-1", "SMK-37 Pro", "SMK-37 Elite", "MKE-P37"];
// a connected device's model, its update loader's "ota-" aside ("ota-SMK-37 Pro" -> "SMK-37 Pro")
export const modelOf = (id) => (id && id.model ? id.model.replace(/^ota-/i, "") : "");
// A channel's package for a model: the channel itself for its own model (the FM-1's package), its entry under
// models for another (make_site.py: product, pkg and sha256 of that model's package of the same build), or null:
// that version has no package for the model.
export function variantFor(chosen, model) {
  const own = (chosen.product || "FM-1_9").split("_")[0];
  if (!model || model === own) return chosen;
  const v = chosen.models && Object.prototype.hasOwnProperty.call(chosen.models, model) ? chosen.models[model] : null;
  if (!v || !v.pkg || !v.pkg.dual || String(v.product).split("_")[0] !== model) return null;
  return { ...chosen, product: v.product, pkg: v.pkg, sha256: v.sha256 };
}

// The m-card build of a channel's FM-1 package (the SD card board's support, a build of its own: make_site.py lists it
// under models as CARD_KEY, the FM-1's identity), or null: that version has none.
export const CARD_KEY = "FM-1 m-card";
export function cardFor(chosen) {
  const v = chosen && chosen.models && Object.prototype.hasOwnProperty.call(chosen.models, CARD_KEY) ? chosen.models[CARD_KEY] : null;
  if (!v || !v.pkg || !v.pkg.dual || !chosen.product || v.product !== chosen.product) return null;
  return { ...chosen, product: v.product, pkg: v.pkg, sha256: v.sha256 };
}

// what pressing Install does for a device: { firmware, resume, boot } or null (nothing to do)
export function planFor(kind, wantBoot) {
  if (kind === "loader") return { firmware: true, resume: true, boot: wantBoot };
  if (kind === "this") return wantBoot ? { firmware: false, resume: false, boot: true } : { firmware: true, resume: false, boot: false };
  if (kind === "open" || kind === "model" || kind === "vendor" || kind === "none") return null;
  return { firmware: true, resume: false, boot: wantBoot };
}
