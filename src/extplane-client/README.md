# ExtPlane client (built into piXPlaneFMCCDU)

A copy of [libXPlane-ExtPlane-Client](https://github.com/kororos/libXPlane-ExtPlane-Client)
(GPL v3, Copyright (C) 2018 shahada abubakar), compiled directly into the
FMC program instead of linking the installed `libXPlaneExtPlaneClient.so`.

Changes from the library:

- **Thread-safe send buffer.** `sendLine()`/`sendData()` are called from the
  keypad and FMC-switching threads while the network thread sends from the
  same buffer. Without a lock this corrupted memory ("double free or
  corruption") when switching FMCs, e.g. selecting ZIB0 (62 subscriptions).
- **Network thread stopped properly.** `ExtPlaneClient` re-declared
  `isRunning`/`stopRequested`, hiding `TCPClient`'s, so deleting a client
  never stopped its thread and freed the object while the thread still ran.
  The destructor now stops and joins the thread.
- **Read fixes.** No write to `buf[-1]` on a read error, no processing after
  an error, fixed-size reads instead of a shrinking read size.
- Non-blocking send errors (`EAGAIN`) no longer drop the connection;
  `MSG_NOSIGNAL` avoids SIGPIPE; output overflow limit raised to 64 KiB.
