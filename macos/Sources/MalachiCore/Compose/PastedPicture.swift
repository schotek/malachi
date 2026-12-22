// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// A picture pasted into the compose editor (the editor bridge's
// "pasteImage" message, `bridgeJS`): the window reads it from the
// pasteboard, writes it into a private file and inserts it as its Insert
// Image does (an inline cid: part). WebKit's own paste would put it in
// under an address the daemon takes out of the draft.

import Foundation

public enum PastedPicture {
    /// The pasteboard types whose bytes go in as they are, most wanted
    /// first, with the file extension each is saved under: the types the
    /// editor shows and Insert Image offers.
    public static let originalTypes: [(type: String, fileExtension: String)] = [
        ("public.png", "png"),
        ("public.jpeg", "jpg"),
        ("com.compuserve.gif", "gif"),
        ("org.webmproject.webp", "webp"),
    ]

    /// The first of `originalTypes` that `available` (the pasteboard's
    /// types) holds; nil when none is there, and the window encodes
    /// whatever image the pasteboard has (TIFF and others) as PNG.
    public static func originalType(in available: [String]) -> (type: String, fileExtension: String)? {
        let have = Set(available)
        return originalTypes.first { have.contains($0.type) }
    }

    /// The file name of a picture pasted at `date`:
    /// `picture-yyyy-MM-dd_HH-mm-ss.<fileExtension>` in `timeZone`.
    public static func fileName(at date: Date, fileExtension: String, timeZone: TimeZone = .current) -> String {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.calendar = Calendar(identifier: .gregorian)
        f.timeZone = timeZone
        f.dateFormat = "yyyy-MM-dd_HH-mm-ss"
        return "picture-" + f.string(from: date) + "." + fileExtension
    }
}
