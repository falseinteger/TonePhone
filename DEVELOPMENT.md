# Development Setup

Step-by-step instructions for setting up a TonePhone development environment from scratch.

---

## Prerequisites

### System Requirements

| Requirement | Version | Notes |
|-------------|---------|-------|
| macOS | 14.0 (Sonoma) or later | Build host |
| Xcode | 15.0 or later | Install from App Store |

### Command Line Tools

Verify Xcode command line tools are installed:

```bash
xcode-select -p
# Should print: /Applications/Xcode.app/Contents/Developer
```

If not installed:

```bash
xcode-select --install
```

### Homebrew Packages

Install required build tools:

```bash
brew install cmake ninja pkg-config
```

Verify versions:

```bash
cmake --version   # 3.20+
ninja --version   # 1.11+
pkg-config --version  # 0.29+
```

---

## Setup Steps

### 1. Clone the Repository

```bash
git clone --recursive https://github.com/falseinteger/TonePhone.git
cd TonePhone
```

The `--recursive` flag clones the git submodules (baresip and libre; librem is part of libre).

If you forgot `--recursive`:

```bash
git submodule update --init --recursive
```

### 2. Build OpenSSL

TonePhone requires OpenSSL for TLS and SRTP. Apple platforms don't ship OpenSSL headers, so we build it ourselves.

```bash
./scripts/build-openssl.sh
```

This downloads OpenSSL 3.4.1, verifies the checksum, and builds static libraries for all platforms (macOS arm64/x86_64, iOS device/simulator).

**Expected output:**

```text
=== Building OpenSSL 3.4.1 ===
Downloading...
Verifying checksum...
Building for macos-arm64...
Building for macos-x86_64...
...
=== OpenSSL build complete ===
```

**Time:** ~5-10 minutes on Apple Silicon

### 3. Build Opus

```bash
./scripts/build-opus.sh
```

This downloads Opus 1.5.2 and builds it for all platforms. baresip's `opus` module links against it.

### 4. Build Core Libraries

Build libre and baresip:

```bash
./scripts/build-core.sh
```

This builds static libraries for all platforms using CMake and Ninja. baresip is built from a copy of the submodule with the fixes in [core/patches](core/patches/README.md) applied; use `--clean` after changing a submodule or a patch.

**Expected output:**

```text
=== Building libre for macos-arm64 (arm64) ===
...
=== Building baresip for macos-arm64 (arm64) ===
...
=== Build complete ===
```

**Time:** ~3-5 minutes on Apple Silicon

### 5. Package XCFrameworks

Combine the built libraries into XCFrameworks for Xcode:

```bash
./scripts/package-xcframework.sh
```

**Expected output:**

```text
=== Creating fat libraries ===
=== Creating XCFrameworks ===
...
output/xcframeworks/
├── libre.xcframework
└── libbaresip.xcframework
```

### 6. Open Xcode Project

```bash
open apps/macOS/TonePhone.xcodeproj
```

Or open manually from Finder.

### 7. Build and Run

1. Select the **TonePhone** scheme in the toolbar
2. Select **My Mac** as the destination
3. Press **⌘R** to build and run

---

## Verification

### Check Build Artifacts

After running all scripts, verify the output:

```bash
# XCFrameworks exist
ls output/xcframeworks/
# Should show: libbaresip.xcframework  libre.xcframework

# Libraries are universal (arm64 + x86_64)
file output/macos-fat/lib/libbaresip.a
# Should show: Mach-O universal binary with 2 architectures
```

### Verify Architecture Support

The app runs natively on both Apple Silicon (arm64) and Intel (x86_64) Macs:

```bash
# Check the built app supports both architectures
file "apps/macOS/build/Release/TonePhone.app/Contents/MacOS/TonePhone"
# Should show: Mach-O universal binary with 2 architectures: [x86_64:Mach-O 64-bit executable x86_64] [arm64]
```

To test on Intel via Rosetta (from Apple Silicon):
1. Right-click TonePhone.app in Finder
2. Select "Get Info"
3. Check "Open using Rosetta"
4. Launch the app and verify initialization logs appear

### Check Xcode Build

In Xcode:

1. Build succeeds without errors (⌘B)
2. App launches without crashes (⌘R)
3. Console shows baresip initialization logs (see below)

### Verify Baresip Initialization

When the app launches, check Xcode's console output (⌘⇧C) for initialization logs:

```text
tp_core: ===== Initialization Summary =====
tp_core: libre version: X.X.X
tp_core: baresip version: X.X.X
tp_core: audio codecs: 3 loaded
tp_core: config path: /Users/.../Library/Application Support/TonePhone
tp_core: =====================================
tp_core: initialized successfully
tp_core: main loop started on background thread
```

Key verification points:
- libre and baresip versions are displayed
- Audio codecs shows 3 or more (g711, opus, etc.)
- "initialized successfully" message appears
- "main loop started" confirms the event loop is running

When the app shuts down, you should see:

```text
tp_core: ===== Shutdown Sequence =====
tp_core: closing event handler...
tp_core: closing user agents...
...
tp_core: =============================
tp_core: shutdown complete
```

### Test Basic Functionality

Without a SIP provider, use the local test server:

```bash
./scripts/dev-sip-server.py --user alice --password secret
```

1. Add an account with the address the server prints, port 5070, UDP, user `alice`, password `secret` (TonePhone › Settings › Accounts, or File › New Account)
2. The account connects and shows its recent calls
3. Type `call` in the server's terminal: the call window opens with Decline and Accept
4. Type `voicemail 2` (with “Show new voicemail” on for the account): the voicemail button shows 2 new messages

To keep test accounts away from your own, launch the built binary with `HOME` and `CFFIXED_USER_HOME` pointing at a scratch directory (see [CLAUDE.md](CLAUDE.md)).

---

### Test In-Band DTMF

After building the core libraries, run this offline check from the repository root.
It decodes the keypad tones after G.711 A-law and µ-law round trips and checks
that a separate stereo call keeps its own queue.

```bash
clang -std=c11 -Wall -Wextra -Werror -Ibridge/include -Ibridge/src \
    -Ioutput/macos-fat/include -Ioutput/macos-fat/include/re \
    bridge/src/tp_inband.c bridge/tests/test_inband.c \
    -Loutput/macos-fat/lib -lre -o build/test_inband
build/test_inband
```

## Common Issues

### "openssl/ssl.h not found"

OpenSSL wasn't built or is missing for the target platform.

**Fix:** Re-run `./scripts/build-openssl.sh`

### "library not found" for `libbaresip.a`, `libre.a` or `libopus.a`

The app links the universal libraries in `output/macos-fat/lib/`, which `package-xcframework.sh` creates.

**Fix:**
1. Ensure `./scripts/build-opus.sh`, `./scripts/build-core.sh` and `./scripts/package-xcframework.sh` completed successfully
2. In Xcode, clean build folder (⌘⇧K)
3. Rebuild (⌘B)

### Undefined symbols for `_deflate` or `_res_query`

System libraries not linked.

**Fix:** Verify linker flags in Xcode:
- Build Settings > Other Linker Flags should include `-lz -lresolv`

### Submodule directories are empty

Git submodules weren't cloned.

**Fix:**

```bash
git submodule update --init --recursive
```

### Build script fails with permission denied

Script isn't executable.

**Fix:**

```bash
chmod +x scripts/*.sh
```

### Architecture mismatch on Apple Silicon

Mixing arm64 and x86_64 binaries.

**Fix:** Clean and rebuild everything:

```bash
rm -rf build/ output/
./scripts/build-openssl.sh
./scripts/build-opus.sh
./scripts/build-core.sh
./scripts/package-xcframework.sh
```

### Xcode shows "missing package" errors

The project doesn't use Swift Package Manager. Ignore or dismiss.

---

## Clean Build

To start completely fresh:

```bash
rm -rf build/ output/
./scripts/build-openssl.sh
./scripts/build-opus.sh
./scripts/build-core.sh
./scripts/package-xcframework.sh
```

---

## Next Steps

- Read [ARCHITECTURE.md](ARCHITECTURE.md) to understand the codebase structure
- Read [BUILDING.md](BUILDING.md) for detailed build system documentation
- Read [CONTRIBUTING.md](CONTRIBUTING.md) for contribution guidelines
- Read [UI_GUIDELINES.md](UI_GUIDELINES.md) for UI development standards

---

## Getting Help

If you're stuck:

1. Check the [Common Issues](#common-issues) section above
2. Search existing [GitHub Issues](https://github.com/falseinteger/TonePhone/issues)
3. Open a new issue with:
   - macOS version
   - Xcode version
   - Full error message
   - Steps you followed
