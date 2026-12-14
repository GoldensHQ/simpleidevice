# simpleidevice

*A fork of [libimobiledevice](https://libimobiledevice.org/) (1.4.0 base) with a
Python-friendly API and a high-level device library (backup/restore, MCInstall
cloud configuration).*

simpleidevice keeps the upstream libimobiledevice C library and command-line
tools, and adds two layers on top of them:

- A **high-level C API** (`simpleidevice/...`) with a single error space,
  thread-local last error, and upstream error mappers, exposed through
  `simpleidevice-1.0.pc` (it rides the existing `libimobiledevice-1.0` dylib).
- An in-process **backup/restore engine** (`sid_backup2_run`) with log,
  progress and cancel callbacks, so `idevicebackup2` is now a thin front-end
  over it.
- An **MCInstall** (`com.apple.mobile.MCInstall`) service for reading and
  writing the device's cloud (supervision) configuration.
- **Apple ID sign-in for sideloading**: GrandSlam SRP login plus remote
  Anisette V3, using the server list published by
  [SideStore/anisette-servers](https://github.com/SideStore/anisette-servers)
  with automatic failover.
- A **Python package** (`python/simpleidevice`) that is a thin `ctypes` layer
  over the `sid_*` API, shaped like `pymobiledevice3` so existing code reads
  the same way. 

## Features

libimobiledevice is a cross-platform software library that talks the protocols
to interact with iOS devices. Unlike other projects, it does not depend on using
any existing proprietary libraries and does not require jailbreaking.

Some key features are:

- **Interface**: Implements many high-level interfaces for device services
- **Implementation**: Object oriented architecture and service abstraction layer
- **Cross-Platform:** Tested on Linux, macOS, Windows and Android platforms
- **Utilities**: Provides various command-line utilities for device services
- **SSL**: Allows choosing between OpenSSL, GnuTLS, or MbedTLS to handle SSL communication
- **Network**: Supports network connections with "WiFi sync" enabled devices
- **Python:** Provides a `ctypes`-based package shaped like `pymobiledevice3`
- **Backup/restore:** In-process engine with progress, logging and cancellation
- **MCInstall:** Cloud (supervision) configuration read/write
- **Apple ID:** GrandSlam sign-in and remote anisette with server failover
- **High-level C API:** Single error space with thread-local last error

The implemented interfaces of many device service protocols allow applications
to:

* Access filesystem of a device
* Access documents of file sharing apps
* Retrieve information about a device and modify various settings
* Backup and restore the device in a native way compatible with iTunes
* Manage app icons arrangement on the device
* Install, remove, list and basically manage apps
* Activate a device using official servers
* Manage contacts, calendars, notes and bookmarks
* Retrieve and remove crashreports
* Retrieve various diagnostics information
* Establish a debug connection for app debugging
* Mount filesystem images
* Forward device notifications
* Manage device provisioning
* Take screenshots from the device screen (requires mounted developer image)
* Simulate changed geolocation of the device (requires mounted developer image)
* Relay the syslog of the device
* Expose a connection for WebKit remote debugging

... and much more.

## Requirements

- `libplist` >= 2.3.0
- `libusbmuxd` >= 2.0.2
- `libimobiledevice-glue` >= 1.3.0
- `libtatsu` >= 1.0.3
- `libcurl` >= 7.86 (HTTP plus WebSocket support for Anisette V3 provisioning)
- An SSL backend: OpenSSL (default), GnuTLS, or MbedTLS
- Python >= 3.9 for the Python package (ctypes only; no Cython needed at
  runtime)

## Installation / Getting started

### Build the C library

First install all required dependencies and build tools. On Debian / Ubuntu:

```shell
sudo apt-get install \
	build-essential \
	pkg-config \
	checkinstall \
	git \
	autoconf \
	automake \
	libtool-bin \
	libplist-dev \
	libusbmuxd-dev \
	libimobiledevice-glue-dev \
	libtatsu-dev \
	libssl-dev \
	libcurl4-openssl-dev \
	usbmuxd
```

NOTE: [libtatsu](https://github.com/libimobiledevice/libtatsu) (and thus
`libtatsu-dev`) is a new library that was just published recently, you have to
[build it from source](https://github.com/libimobiledevice/libtatsu?tab=readme-ov-file#building).

If you want to optionally build the documentation or the legacy Cython bindings
use:

```shell
sudo apt-get install \
	doxygen \
	cython
```

Then clone the actual project repository:

```shell
git clone https://github.com/GoldensHQ/simpleidevice.git
cd simpleidevice
```

Now you can build and install it:

```shell
./autogen.sh
make
sudo make install
```

If you require a custom prefix or other option being passed to `./configure`
you can pass them directly to `./autogen.sh` like this:

```bash
./autogen.sh --prefix=/opt/local --enable-debug
make
sudo make install
```

By default, OpenSSL will be used as TLS/SSL library. If you prefer GnuTLS,
configure with `--with-gnutls` like this:

```bash
./autogen.sh --with-gnutls
```

MbedTLS is also supported and can be enabled by passing `--with-mbedtls` to
configure. If mbedTLS is not installed in a default location, you need to set
the environment variables `mbedtls_INCLUDES` to the path that contains the
MbedTLS headers and `mbedtls_LIBDIR` to set the library path. Optionally,
`mbedtls_LIBS` can be used to set the library names directly. Example:

```bash
./autogen.sh --with-mbedtls mbedtls_INCLUDES=/opt/local/include mbedtls_LIBDIR=/opt/local/lib
```

### Python package

The Python package lives in `python/`. It loads `libimobiledevice-1.0` (the
simpleidevice build) at runtime, so build and install the C library first (or
point `SIMPLEIDEVICE_LIBRARY` at a built copy).

```shell
cd python
pip install -e .
```

If the library is not on the default search path, point at it:

```shell
SIMPLEIDEVICE_LIBRARY=/path/to/libimobiledevice-1.0.dylib pip install -e .
```

## Usage

### Python

```python
from simpleidevice import LockdownClient, list_devices
from simpleidevice.afc import AfcService
from simpleidevice.backup2 import Mobilebackup2Service
from simpleidevice.services import MobileConfigService

devices = list_devices()
client = LockdownClient()
print(client.get_info())

afc = AfcService(client)
print(afc.listdir("/"))

backup = Mobilebackup2Service(client)
backup.backup("/tmp/backups", full=True)
```

MCInstall cloud (supervision) configuration is asynchronous:

```python
import asyncio
from simpleidevice.services import MobileConfigService


async def main():
    async with MobileConfigService(client) as mc:
        config = await mc.get_cloud_configuration()
        print(config)


asyncio.run(main())
```

### C

Compile against the high-level API with pkg-config:

```shell
pkg-config --cflags --libs simpleidevice
```

The umbrella header is `<simpleidevice/simpleidevice.h>`.

### Apple ID sign-in (sideloading)

Free-account sideloading starts by signing in with an Apple ID.  The library
fetches the Anisette V3 server list from SideStore at runtime, picks a server,
provisions a local machine identity if needed, and signs in to GrandSlam with
SRP-6a.  If a server fails, the next one is tried automatically.  The password
is never written to disk.

```c
#include <simpleidevice/simpleidevice.h>

/* Answer a two-factor prompt.  `answer` receives a code, "d" (send to
 * trusted devices), "p<id>" (send SMS to that trusted number) or "q". */
static sid_error_t two_factor(const sid_two_factor_request_t *request,
                              char *answer, size_t answer_len, void *user)
{
	(void)user;
	if (request->kind == SID_2FA_DEVICE)
		snprintf(answer, answer_len, "%s", "123456"); /* ask the user instead */
	else
		snprintf(answer, answer_len, "%s", "p1");     /* pick trusted number 1 */
	return SID_E_SUCCESS;
}

sid_anisette_t *anisette = NULL;
sid_apple_id_t *account = NULL;
char *token = NULL;

if (sid_anisette_new(&anisette) == SID_E_SUCCESS &&
    sid_apple_id_new(&account, "me@icloud.com", anisette, two_factor, NULL)
        == SID_E_SUCCESS &&
    sid_apple_id_login(account, "app-specific-password") == SID_E_SUCCESS &&
    sid_apple_id_get_app_token(account, "com.apple.gs.xcode.auth", &token)
        == SID_E_SUCCESS) {
	/* Feed `token` to the certificate/provisioning step of the sideloader. */
}

sid_apple_id_free_string(token);
sid_apple_id_free(account);
sid_anisette_free(anisette);
```

Use `sid_anisette_fetch_servers()` to display the servers available from
https://github.com/SideStore/anisette-servers, or
`sid_anisette_set_urls()` to pin your own server(s).  Set
`SID_ANISETTE_SERVERS_URL` to use a different server-list repository, or set
`SID_ANISETTE_SERVER` (also `SID_ANISETTE_SERVER_URL`, `ALTSERVER_ANISETTE_SERVER`,
or `ANISSETTE_SERVER`) to force one server (or a comma-separated list of
servers) without changing code.  The provisioning identity is cached at
`~/.simpleidevice/anisette_state.json` (override with
`sid_anisette_set_state_path()`).

GrandSlam (`gsa.apple.com`, with `gsd.apple.com` as a fallback) is used for the
Apple ID endpoints; set `SID_GSA_HOST` to pin one host explicitly.  Both
`Apple Root CA` and `Apple Root CA - G3` are trusted for these requests.  If
V3 provisioning cannot reach Apple's MidService in time, the provider falls
back to the servers' V1 `/` endpoint, which returns machine headers directly.

### System keyring (optional)

When built with keyring support (auto-detected: libsecret on Linux/BSD, the
Keychain on macOS, Credential Manager on Windows; disable with
`--without-keyring`), secrets can be stored in the OS keyring.  Check
`sid_keyring_available()` / `sid_keyring_backend()` at runtime — with no backend
the API is still exported but returns `SID_E_NOT_SUPPORTED`.

```c
#include <simpleidevice/keyring.h>

if (sid_keyring_available())
    sid_keyring_set("simpleidevice.appleid", "me@icloud.com", "app-password");
```

```python
from simpleidevice import keyring

keyring.set_secret("me@icloud.com", "app-password")
password = keyring.get_secret("me@icloud.com")
```

The `ideviceappleid` tool uses `--keyring` to read a stored password,
`--save-password` to store one after a successful sign-in, and `--forget` to
delete it.

### Utilities

The library bundles the following command-line utilities in the tools directory:

| Utility                    | Description                                                        |
| -------------------------- | ------------------------------------------------------------------ |
| `ideviceappleid`           | List anisette servers / Apple ID sign-in for sideloading           |
| `idevice_id`               | List attached devices or print device name of given device         |
| `idevicebackup`            | Create or restore backup for devices (legacy)                      |
| `idevicebackup2`           | Create or restore backups for devices running iOS 4 or later       |
| `idevicebtlogger`          | Capture Bluetooth HCI traffic from a device (requires log profile) |
| `idevicecrashreport`       | Retrieve crash reports from a device                               |
| `idevicedate`              | Display the current date or set it on a device                     |
| `idevicedebug`             | Interact with the debugserver service of a device                  |
| `idevicedebugserverproxy`  | Proxy a debugserver connection from a device for remote debugging  |
| `idevicediagnostics`       | Interact with the diagnostics interface of a device                |
| `ideviceenterrecovery`     | Make a device enter recovery mode                                  |
| `ideviceimagemounter`      | Mount disk images on the device                                    |
| `ideviceinfo`              | Show information about a connected device                          |
| `ideviceinstaller`         | Install, upgrade, uninstall and list apps on a device              |
| `idevicename`              | Display or set the device name                                     |
| `idevicenotificationproxy` | Post or observe notifications on a device                          |
| `idevicepair`              | Manage host pairings with devices and usbmuxd                      |
| `ideviceprovision`         | Manage provisioning profiles on a device                           |
| `idevicescreenshot`        | Gets a screenshot from the connected device                        |
| `idevicesetlocation`       | Simulate location on device                                        |
| `idevicesyslog`            | Relay syslog of a connected device                                 |
| `afcclient`                | Interact with device filesystem via AFC/HouseArrest                |

Please consult the usage information or manual pages of each utility for a
documentation of available command line options and usage examples like this:

```shell
ideviceinfo --help
man ideviceinfo
```

## High-level C API modules

| Header                           | Purpose                                      |
| -------------------------------- | -------------------------------------------- |
| `simpleidevice/common.h`         | Shared types, error codes, logging helpers   |
| `simpleidevice/device.h`         | Device discovery, lockdown, pairing          |
| `simpleidevice/afc.h`            | AFC filesystem access                       |
| `simpleidevice/installation_proxy.h` | App installation / management           |
| `simpleidevice/house_arrest.h`   | App container / document access             |
| `simpleidevice/diagnostics.h`    | Diagnostics relay                           |
| `simpleidevice/springboard.h`    | SpringBoard icon state / wallpaper          |
| `simpleidevice/screenshot.h`     | Screenshots                                 |
| `simpleidevice/syslog.h`         | Syslog relay                                |
| `simpleidevice/notification_proxy.h` | Notification proxy                      |
| `simpleidevice/backup2.h`        | Backup / restore engine                     |
| `simpleidevice/mobileconfig.h`   | MCInstall cloud (supervision) configuration |
| `simpleidevice/apple_id.h`       | Apple ID sign-in, anisette servers, app tokens |
| `simpleidevice/developer.h`      | Developer Portal: teams, device registration, free certificates |

## Contributing

We welcome contributions from anyone and are grateful for every pull request!

If you'd like to contribute, please fork the `master` branch, change, commit and
send a pull request for review. Once approved it can be merged into the main
code base.

If you plan to contribute larger changes or a major refactoring, please create a
ticket first to discuss the idea upfront to ensure less effort for everyone.

Please make sure your contribution adheres to:

* Try to follow the code style of the project
* Commit messages should describe the change well without being too short
* Try to split larger changes into individual commits of a common domain
* Use your real name and a valid email address for your commits

We are still working on the guidelines so bear with us!

## Links

* Repository: https://github.com/GoldensHQ/simpleidevice.git
* Issue Tracker: https://github.com/GoldensHQ/simpleidevice/issues

## License

This library and utilities are licensed under the [GNU Lesser General Public
License v2.1](https://www.gnu.org/licenses/lgpl-2.1.en.html), also included in
the repository in the `COPYING` file.

## Credits

Apple, iPhone, iPad, iPod, iPod Touch, Apple TV, Apple Watch, Mac, iOS,
iPadOS, tvOS, watchOS, and macOS are trademarks of Apple Inc.

This project is an independent software and has not been authorized, sponsored,
or otherwise approved by Apple Inc.

README Updated on: 2026-12-05
