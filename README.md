# Pair IDE

Pair IDE is a Qt desktop editor for up to four people on the same local network. Everyone can edit one file together or work in different tabs. Each guest needs their own copy of Pair IDE.

1. Run `~/IDE/build/pairide`. Open existing UTF-8 files or create fresh tabs.
2. Choose **Collaborate**, then **Host**. Share the host's local address, port, and join code.
3. On each guest computer, open Pair IDE, choose **Collaborate**, fill in the host details, and choose **Join**.
4. The host uses **Save** to write the current tab to disk. Guests see the same contents and names without needing copies of the original files.

Sessions use an invitation code over unencrypted TCP. Use a trusted local network. If guests cannot connect, check that they can reach the host on the selected TCP port (4242 by default).

Open files are limited to 100,000 UTF-16 code units. Each document has a 200,000-unit edit budget that includes deleted text. To reset that budget, save the document, stop sharing, close and reopen its tab, then start a new session.

| Shortcut | Action |
| --- | --- |
| Ctrl+N | New tab |
| Ctrl+O | Open a file |
| Ctrl+S | Save the current file |
| Ctrl+W | Close the saved tab after sharing stops |
| Ctrl+Shift+J | Open collaboration controls |
| Tab | Insert four spaces |
| Ctrl+Q | Quit |

Run `bin/build` to compile, `bin/test` to verify loopback collaboration and desktop startup, or `bin/install` to build the Arch package. Use `bin/install -i` to also install it in the app launcher with pacman.
