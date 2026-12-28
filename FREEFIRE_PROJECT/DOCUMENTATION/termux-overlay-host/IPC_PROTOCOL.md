# Local IPC protocol

**Transport:** Linux abstract-namespace Unix domain stream socket.

- Abstract socket name: @termux_overlay_v1 (native address begins with NUL).
- One command per connection.
- ASCII text, newline terminated.
- Server replies with OK\n or ERR <reason>\n, then closes the connection.

## Commands

- RECT x y width height\n — set one rectangle in overlay-view pixel coordinates.
- CLEAR\n — clear or hide the rectangle.

Coordinates are integer pixels relative to the overlay View's top-left. Width and height must be positive. The client restricts values to 0–16384.

## Client

c/overlay_client.c implements the native client. Examples:

~~~
./overlay_client rect 32 100 218 400
./overlay_client clear
~~~

## Server status

The Android service-side receiver is **not implemented yet**. The client is a prepared protocol endpoint, not a completed bridge. Implement the Android receiver using android.net.LocalServerSocket (abstract namespace) or an equivalent AF_UNIX listener, parse commands off the UI thread, and post View changes to the main thread. The service should own the socket lifecycle and close it in onDestroy().
