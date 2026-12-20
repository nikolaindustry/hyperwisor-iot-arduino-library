# Changelog

Arduino Library Manager indexes **git tags**, not the version in
`library.properties`. Only `v3.0.0` was ever tagged, so 3.0.1 through 3.2.0
exist in this repository but never reached anyone installing from Library
Manager. Updating from 3.0.0 therefore brings four releases at once, including
a security fix.

## 3.5.0

Name the device from the sketch.

- **`setDeviceName(name)`** sets what the router shows in its client list.
  Every unit used to report `NIKOLAINDUSTRY_Device`, so four of them in one
  house were four identical rows with no way to tell them apart. A hostname
  may only contain letters, digits and hyphens, so anything else becomes a
  hyphen and the result is trimmed to 32 characters -- `"Kitchen Boiler"`
  reaches the router as `Kitchen-Boiler` instead of being dropped.
- **`setProvisioningAP(ssid)`** changes the setup network's name while keeping
  the library's default password. The existing two-argument form is unchanged.
- **`setProvisioningPassword(password)`** changes the setup network's password
  while keeping the default name. Under 8 characters is refused and the
  previous password kept: WPA2 cannot take a shorter key, and `softAP()`
  answers one by bringing the network up **open**, silently, so a product
  shipped that way looks secured and is not.
- **`macSuffix()`** returns the last three bytes of the chip's MAC, for
  building a name that is unique per unit. It reads the eFuse rather than
  `WiFi.macAddress()`, which has nothing to report before Wi-Fi has started
  and answers with zeros -- the first build of this feature produced
  `Acme-Boiler-000000` on a chip whose MAC ends 72:1d:30, found by flashing it.
- **`getDeviceName()`** reads back the sanitised router name.
- Both names must be set before `begin()`: the access point is raised inside
  it, and the hostname goes out in the DHCP request.
- The provisioning example told you to join `NIKOLAINDUSTRY_Setup`, which no
  version of this library has ever advertised. Corrected, and it now shows
  both calls. `keywords.txt` had also drifted: `setProvisioningAP` and
  `setFirmwareVersion` were missing, so neither highlighted in the IDE.

## 3.4.0

Send many readings in one request.

- **`insertDatainDatabaseBatch(productId, deviceId, tableName, count, rowBuilder)`**
  stores 1–100 rows with a single HTTPS call and returns `true` when all were
  stored. A device that collects readings and sends them together uses less
  power and data, and puts far less load on the server than one request per
  reading.
- The server now checks every write: the table must exist in the product's
  database, the device must belong to the product, each row must be at most
  8 KB, and a device may write up to 120 rows a minute. Existing
  `insertDatainDatabase` calls are unchanged.

## 3.3.4

Two diagrams, because some of this is a shape rather than a list.

- **Getting connected** — the whole lifecycle, including the branch that
  catches people: a device whose key was never registered is refused as
  `unknown device`, and because it has credentials it will *not* raise its
  access point again. The dotted edge back to provisioning is a manual step,
  and the diagram says so rather than implying it recovers on its own.
- **How a message flows** — dashboard to relay to handler, and back. It exists
  to teach one idea that the API list cannot: the thing you received `from` is
  the thing you send `to`. Once that lands, widgets, dialogs, the data logger
  and the database all stop looking like separate APIs.

Mermaid, so GitHub renders it inline and it cannot drift from the repository
the way an exported image would. Both verified rendering before release.

## 3.3.3

Documentation. The README now covers the whole API, not a tenth of it.

Roughly forty public methods existed and five were documented. Widgets, the
platform database, network time, dialogs and the data logger were all absent,
so the only way to find them was to read the header.

- **Dashboard widgets** — all five `updateWidget()` overloads, plus countdown,
  flight attitude, heat map, the 3D viewer and widget positioning, with the
  `HeatMapPoint` and `ThreeDModelUpdate` structs written out.
- **Dialogs** — `info`, `success`, `warning`, `error`, `risk`, `showDialog`.
- **Telemetry and storage** — the data logger and the four database calls.
  `getDatabaseData()` is asynchronous; its rows arrive at the command handler,
  which was not obvious and is now stated.
- **Network time** — and that `initNTP()` is not called for you.
- **GPIO persistence, identity, configuration, platform services.**

Also corrects an error introduced in 3.3.1: the command-handler example had the
wrong signature. `setUserCommandHandler()` takes `void(JsonObject &msg)` — the
whole message, from which you read `from` and `payload` — not a per-command
callback. The example now matches `examples/CommandHandler`.

## 3.3.2

Packaging. The library people download is now a third of the size.

Arduino Library Manager packages the whole repository, so anything tracked
here is downloaded by everyone who installs Hyperwisor-IOT. Two directories
were riding along:

- `.qoder/repowiki/` — 916 KB of generated API documentation across 28 files.
  Besides the weight, it was a second and unmaintained description of this
  library, certain to drift from the README and contradict it.
- `.vscode/` — editor configuration, including a hardcoded `/Users/user`
  include path. Machine-specific, and useless to anyone else.

Both are untracked and ignored now. Nothing in `src/` changed.

## 3.3.1

Documentation only; no code change.

- The Library Manager description named **nikolaindustry-realtime** as the
  transport. That service was retired on 2026-07-30 and has since been
  repurposed for unrelated work, so the listing was pointing users at a system
  that is no longer part of this platform. The library itself has always
  connected to the correct secure relay.
- The README linked twice to `github.com/your-org/nikolaindustry-realtime`, a
  placeholder that was never a real address.
- Rewrote the README around what a developer actually needs: how a device gets
  onto an account, how commands arrive, what reconnection now does, and the
  API in one table. The full licence text is linked rather than inlined, and
  the invitation to send pull requests is gone — it contradicted a licence that
  does not permit derivative works.

## 3.3.0

**Reconnects back off, and spread across a fleet.**

`setReconnectInterval(2000)` was fixed, forever, with no jitter. On one board
that is a fast reconnect. Across many devices it is the worst failure mode
there is: anything that drops everyone at once — a server restart, an upstream
blip — has every device retrying every 2 seconds in lockstep, and the storm
never thins out because the interval never grows.

- Reconnects now back off 2s, 4s, 8s … capped at 60s.
- Each retry lands on a random point in a window as wide as the wait itself,
  so a fleet spreads out instead of arriving together. The spread widens with
  the delay, which is where it is needed: a long backoff means a long outage
  means the biggest crowd.
- A **rejected identity** is paced differently from a dead host. `auth_fail`
  previously only logged; it now records that the server answered and said it
  does not know this device, which almost always means onboarding is still in
  flight and the credential row is seconds away. That gets a flat 5s retry and
  no escalation, rather than being pushed out to a minute at exactly the moment
  it was about to succeed.
- The attempt counter resets on `auth_ok`, not on the socket opening. The
  transport coming up is not success when the handshake is what decides.

**What you will notice on a single device:** after a long outage, reconnection
can now take up to about 90 seconds rather than retrying every 2. That is the
deliberate cost of not having a fleet stampede a server. A device recovering
from an ordinary blip is on attempt 0, which is 1–3 seconds — no slower than
before.

## 3.2.0 — never released until now

**SECURITY: a provisioning access point per device, not one for all.**

## 3.1.0 — never released until now

A device reports which firmware it is running.

## 3.0.2 — never released until now

The connection-status callback is exposed.

## 3.0.1 — never released until now

Nothing is sent before the server says `auth_ok`, and recovery is faster.

A sketch publishes on its own timer and knows nothing about the handshake, so a
sensor reading could land in the window between "sent auth" and
"authenticated". That stray frame was treated as a failed handshake and the
connection was closed, so the device reconnected into the same race — a loop
that looked like a valid device being rejected.

The handshake's own frames bypass that gate, which they must: the auth reply is
by definition sent while unauthenticated, so routing it through the gate would
drop the one frame that ends the unauthenticated state.

## 3.0.0

Last version available through Library Manager before 3.3.0.
