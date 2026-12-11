# Immediate multi-device clipboard sharing (protocol 1.9)

This change extends the existing clipboard-sharing setting. Install the same
updated build on the server and clients to enable the new file and offer
protocol. Existing 1.6–1.8 clients can continue using the text/image clipboard
protocol; they are not sent unknown file bundles or offer control messages.

## Behaviour

* A completed local copy is published to all connected, configured computers
  without moving the pointer. The origin is never overwritten by its own
  broadcast. Disabled clipboard sharing still prevents synchronization.
* Serialized data within the server's existing clipboard size setting
  (default 3 MiB) is delivered automatically.
* For larger data, protocol 1.9 first transmits a size-only offer. Each receiving
  computer sees a tray notification and a Yes/No dialog. The default is No;
  unanswered requests expire. The server only requests the actual payload
  from the source after at least one intended recipient agrees. It relays the
  validated bytes only to recipients that accept. An application must not
  replace the old clipboard just because an offer arrived.
* The existing status bar shows received bytes/percentage; the tray tooltip
  also shows the transfer percentage. Completion means bytes have arrived, not
  necessarily that the platform's clipboard accepted every native format.
* File copies include filenames and real bytes, no extension allowlist. The
  receiver stages regular files locally and exposes native clipboard file
  references (CF_HDROP on Windows, file URLs on macOS, text/uri-list on supported
  X11/Wayland desktops). Pasting then copies the local staged files.

## Limits and safety

This is still the existing **in-memory** chunk transport, so a file bundle is
limited to 128 MiB, up to 256 regular files. Approved oversize clipboard
payloads have a corresponding fixed ceiling. It does not yet stream arbitrary
gigabyte-size files, copy directory trees, dereference symbolic links, or
synchronize offline machines. A bundle containing invalid or ambiguous
filenames fails closed. Only basenames are transmitted; absolute source paths
are not reconstructed. Staged files reside in private temporary directories;
the eight most recent distinct staged bundles are retained while the core
runs. Paste before stopping the core.

New large-transfer approvals are tied to the clipboard ID, single offer token,
and declared size. A declined/unapproved payload cannot be buffered above the
configured size. Decisions must come from the local core IPC peer in the same
interactive user/session; unsupported peer-credential platforms fail closed.
Use the existing TLS and trusted-device settings, especially with immediate
broadcast enabled.

## Validation checklist

1. Connect three upgraded devices. Copy plain text on the server, then on each
   client without moving the mouse; verify all other clipboards update.
2. Copy successive distinct values from the same device, then near-simultaneous
   values from different devices. Verify no feedback loop.
3. Copy a small extensionless file, binary file, PDF, image and multiple files.
   Paste into a local file manager on each receiver; compare byte checksums.
4. Set automatic limit to 3 MiB; copy a 10 MiB file; accept on one peer and
   decline on another. Verify the declined peer keeps its previous clipboard.
   Repeat originating on both server and client.
5. Verify no payload bytes start flowing until some recipient accepts; check
   progress to completion on the accepting peer. Let a prompt expire and
   disconnect an accepting peer before completion.
6. Disable sharing; verify both automatic and approved transfer stop. Repeat
   with a legacy peer to check compatibility.
7. Windows desktop and service modes, macOS Intel/Apple Silicon, X11 with
   XFixes, and Wayland with a clipboard-capable portal all require real-device
   copy/paste testing. File staging permissions in Windows service mode need
   explicit validation.

Regression tests cover binary file bundle round-trip, truncated bundle rejection,
offer metadata without payload, matching approval identity/size, and chunk
identity matching, alongside the original clipboard and chunk tests.
