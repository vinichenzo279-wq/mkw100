# MKW100 online server

`runtime/netplay-server` is MKW100's online lobby on its own: the Worldwide / Regional search
(`runtime/src/hle/netplay_lobby.cpp`) and every group's race room (the lockstep relay,
`netplay_relay.cpp`). Every game sends only to the server, the room's host included. No player needs
an open port, so players on any PC or network can meet. A game can still run the lobby itself
(`MKW100_NETPLAY_LOBBY_SERVE=7200`) for a LAN or a test. The server is that same code without the
game.

## Ports and traffic

- UDP 7200: the lobby (`--port`).
- UDP 7110-7125: the race rooms, one per group while it plays (`--rooms FIRST-LAST`). 16 ports
  means 16 groups at once. Open the whole range.

The server receives each player's 340-byte datagram every race frame and sends every player the
other humans' inputs (netplay.md, "Bandwidth"). While a room races:

| Humans in the room | Server in | Server out |
|---|---|---|
| 12 | about 0.25 MB/s | about 0.3-0.4 MB/s |
| 24 | about 0.5 MB/s | about 1.1-1.4 MB/s |
| 100 | about 2 MB/s | about 17 MB/s |

Out of a 10 TB monthly allowance, that is about 2,000 hours of 24-human racing a month. The relay
needs little CPU: one thread per room, which mostly copies datagrams.

## Hosting on your own PC (Windows)

The host's PC runs the server next to its own game. A 24-human room needs about 10 Mbit/s of
upload while it races, so a usual home connection carries one or two rooms.

1. Install MKW100 from this checkout as usual (`Install-MKW100.cmd`). Everyone needs the same
   version: the same commit, without local changes.
2. Double-click **Host-OnlineServer.cmd**. It builds the server the first time (with the
   WiiCompiled toolkit the install remembers) and runs it in its window, which shows this PC's
   address on your network and what to set up. Close the window to stop the server. Each run's
   log is in `build-server\logs`.
3. Set up once, for players on other networks:
   - **Router:** forward UDP 7200 and UDP 7110-7125 to this PC's network address (the router's
     "port forwarding" or "virtual server" settings).
   - **Windows Firewall:** when Windows asks about `mkw100-server`, allow it. If it never asks,
     the server's window shows a `New-NetFirewallRule` line to run once in PowerShell as
     administrator.
   - **Your public address:** your router's status page shows it, or search "what is my IP" in a
     browser. If the router's own internet address differs from it, your provider shares one
     address among customers (CGNAT) and forwarding can't work. Use Tailscale then: players join
     with your Tailscale address (100.x), and nothing needs forwarding.
4. Every player, you included, double-clicks **Play-Online.cmd** and types the server's address:
   `127.0.0.1` on the server's own PC, your public (or Tailscale) address everywhere else. It
   remembers the address. In the game: Nintendo WFC, then Worldwide.

`Play-Online.cmd` sets `MKW100_NETPLAY_WFC=1` (the WFC button opens the game's online pages) and
`MKW100_NETPLAY_LOBBY=HOST:7200` for the game it starts (`scripts/mkw100/play-online.ps1`).

## Hosting in the cloud for free: Oracle Cloud Always Free

Oracle's Always Free tier has small VMs that don't expire. It also includes 10 TB of outbound
traffic a month, more than the other free tiers. The others charge for traffic past a few GB,
or end after a trial. Sign-up needs a card to verify identity; Always Free resources aren't
charged. The account is yours to create. Check Oracle's current terms on its
[Always Free resources page](https://docs.oracle.com/en-us/iaas/Content/FreeTier/resourceref.htm):
a July 2026 report said the Arm (Ampere A1) allowance dropped from 4 cores / 24 GB to 2 cores /
12 GB. Either is far more than the server needs.

1. Create an instance: shape VM.Standard.A1.Flex (Arm, 1 core and 6 GB is plenty) or
   VM.Standard.E2.1.Micro (AMD), image Ubuntu. Keep the SSH key it offers.
2. Let the ports in. Oracle's network blocks them by default, and so does the VM's own firewall:
   - In the console, open the instance's subnet, then its security list. Add an ingress rule:
     source 0.0.0.0/0, protocol UDP, destination port 7200. Add a second rule for 7110-7125.
   - On the VM (Oracle's Ubuntu images let in only SSH):
     ```sh
     sudo iptables -I INPUT 6 -p udp --dport 7200 -j ACCEPT
     sudo iptables -I INPUT 6 -p udp --dport 7110:7125 -j ACCEPT
     sudo netfilter-persistent save
     ```
3. Build the server on the VM:
   ```sh
   sudo apt update && sudo apt install -y build-essential cmake git
   git clone <the MKW100 repository> mkw100 && cd mkw100
   cmake -S runtime/netplay-server -B build-server -DCMAKE_BUILD_TYPE=Release
   cmake --build build-server
   ```
   The build needs only `runtime/netplay-server` and these files from `runtime/src/hle`:
   `netplay_lobby.*`, `netplay_relay.*` and `netplay_protocol.h`. Copying just those works too.
4. Run it as a service, so it restarts with the VM. Save this as
   `/etc/systemd/system/mkw100-server.service` (change the paths and user to yours):
   ```ini
   [Unit]
   Description=MKW100 online server
   After=network-online.target

   [Service]
   ExecStart=/home/ubuntu/mkw100/build-server/mkw100-server --port 7200 --rooms 7110-7125
   User=ubuntu
   Restart=always

   [Install]
   WantedBy=multi-user.target
   ```
   ```sh
   sudo systemctl daemon-reload && sudo systemctl enable --now mkw100-server
   journalctl -u mkw100-server -f   # its log: groups, rooms, joins, each room's traffic
   ```
5. Players start **Play-Online.cmd** and type the VM's public IP, then go to Nintendo WFC, then
   Worldwide.

## Building on Windows

`Host-OnlineServer.cmd` builds it. By hand, with the WiiCompiled toolkit's compiler
(`<install>\Toolkit\llvm-mingw\bin`) or any C++17 compiler:

```powershell
x86_64-w64-mingw32-clang++ -std=c++17 -O2 -Iruntime/netplay-server/include -Iruntime/src/hle runtime/netplay-server/main.cpp runtime/src/hle/netplay_lobby.cpp runtime/src/hle/netplay_relay.cpp -o build-server/mkw100-server.exe -static -lws2_32
```

## How it works

- A game searching (lobby protocol 3) sends its exe's build hash and its pack's name hash. The
  lobby groups games by mode, build and pack. A different build or pack gets a group of its own,
  never a refusal. Test tools (`netplay_hub.py --lobby`) join any group.
- The first game in a group opens the group's race room on the next free room port. The group
  carries that port and address 0, meaning "the lobby's address": each game joins at the address it
  used for the lobby.
- The group's host (its earliest game) joins the room for slot 0 and starts the races. The others
  join any slot. The relay keeps slot 0 free for the host.
- When the host leaves the room (it sends Leave, or goes quiet for 30 s outside a race), the room
  closes for everyone. The lobby then opens a new room on the next port for the group's next host,
  and the games join that one (`RaceRoomFrame`: the port changed).

## Limits (first version)

- No authentication: any program that knows a room's port can ask for slot 0 before the host
  does, or join as a test tool. Fine among friends; a public server needs a token from the lobby.
- A host that leaves mid-race ends the race for everyone.
- One UDP port per group, so the firewall and router open a range. Many rooms on one port would need the
  relay to tell rooms apart by a room id.
- `MKW100_NETPLAY_RELAY_LAG` / `_LOSS` and `MKW100_NETPLAY_LOBBY_VIEW` are test settings. They work
  on the server too, but leave them unset there.
