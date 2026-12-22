// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Messages (docs/api.md §3, §4.3; types.go "Messages"). Everything here
// that came from a message is hostile input: display it as plain text.

import Foundation

/// api.Address: a parsed RFC 5322 mailbox. Both fields are attacker-controlled
/// display data; never interpret them as markup.
public struct Address: Codable, Sendable, Hashable {
    public var name: String?
    public var address: String

    public init(name: String? = nil, address: String) {
        self.name = name
        self.address = address
    }
}

/// api.OutboxInfo: the delivery state of a message in the outbox folder.
public struct OutboxInfo: Codable, Sendable, Equatable {
    public var state: OutboxState
    public var attempts: Int
    /// Set while queued after a transient failure.
    public var nextAttemptAt: Date?
    /// The last failure; absent before the first attempt and after a success.
    public var error: RPCError?

    public init(state: OutboxState, attempts: Int, nextAttemptAt: Date? = nil, error: RPCError? = nil) {
        self.state = state
        self.attempts = attempts
        self.nextAttemptAt = nextAttemptAt
        self.error = error
    }
}

/// api.MessageSummary: the list-view projection of a message. Never contains
/// body content beyond `snippet`, plain text derived by the daemon.
public struct MessageSummary: Codable, Sendable, Equatable {
    public var id: MessageID
    public var accountId: AccountID
    public var folderId: FolderID
    /// The conversation; nil only for a message an older daemon stored that
    /// has not been linked yet.
    public var threadId: ThreadID?
    @NullAsEmpty public var from: [Address]
    public var to: [Address]?
    public var subject: String
    /// Best-effort when the header is garbage.
    public var date: Date
    public var snippet: String
    @NullAsEmpty public var flags: [Flag]
    public var hasAttachments: Bool
    public var size: Int
    /// Present only for a message in the account's outbox folder.
    public var outbox: OutboxInfo?
    /// Present only for a message of a jira account: the issue and which
    /// part of it the message is (the subject is "KEY: Summary").
    public var issue: MessageIssue?
    /// Present only for a message the daemon classified as bulk mail from
    /// its headers (newsletter, mailing list, automated); absent for
    /// personal mail, issue-tracker items and rows not classified yet.
    public var bulk: BulkInfo?
    /// Present only for a message with a calendar part the daemon read: what
    /// the list pill and a notification show. In `message.get` the same JSON
    /// key carries the whole card (`Message.invitation`); a `Message`'s
    /// summary leaves this nil.
    public var invitation: InvitationSummary?
    /// The daemon's record says the message (any copy with the same
    /// Message-ID) is saved in an enabled CRM account (§4.17); a display
    /// cache, the CRM is the truth.
    @DefaultFalse public var crmSaved: Bool
    /// An open task (not done or cancelled) is linked to the message, by
    /// its Message-ID and account, so every copy has it (§4.23).
    @DefaultFalse public var hasTask: Bool
    /// The verdict of the message's signature (§4.22): the list's icon.
    /// Absent without a signature that is the verdict of the whole message
    /// and while it is pending. In `message.get` the same JSON key carries
    /// the `SignatureSummary` (`Message.signature`); a `Message`'s summary
    /// leaves this nil.
    public var signature: MessageSignature?

    public init(
        id: MessageID, accountId: AccountID, folderId: FolderID, threadId: ThreadID? = nil,
        from: [Address], to: [Address]? = nil, subject: String, date: Date, snippet: String,
        flags: [Flag], hasAttachments: Bool, size: Int, outbox: OutboxInfo? = nil, issue: MessageIssue? = nil,
        bulk: BulkInfo? = nil, invitation: InvitationSummary? = nil, crmSaved: Bool = false,
        hasTask: Bool = false, signature: MessageSignature? = nil
    ) {
        self.id = id
        self.accountId = accountId
        self.folderId = folderId
        self.threadId = threadId
        self.from = from
        self.to = to
        self.subject = subject
        self.date = date
        self.snippet = snippet
        self.flags = flags
        self.hasAttachments = hasAttachments
        self.size = size
        self.outbox = outbox
        self.issue = issue
        self.bulk = bulk
        self.invitation = invitation
        self.crmSaved = crmSaved
        self.hasTask = hasTask
        self.signature = signature
    }
}

/// api.BulkKind: what kind of bulk mail a message is (an open enum).
public struct BulkKind: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// Marketing or newsletter mail (List-Unsubscribe without a discussion
    /// list's List-Post).
    public static let newsletter: BulkKind = "newsletter"
    /// A discussion mailing list (List-Id with a List-Post address).
    public static let list: BulkKind = "list"
    /// Machine-sent mail without an unsubscribe offer (Auto-Submitted,
    /// Precedence bulk/junk/list): receipts, tickets, notifications.
    public static let automated: BulkKind = "automated"
}

/// api.BulkInfo: classifies a bulk message. Every string is cleaned by the
/// daemon (no control or bidi characters) but still comes from the mail.
public struct BulkInfo: Codable, Sendable, Equatable {
    public var kind: BulkKind
    /// The List-Id identifier, lower case, without the angle brackets;
    /// set for lists and, when the header exists, for newsletters.
    public var listId: String?
    /// The lower-case domain of the From address, for display.
    public var domain: String?

    public init(kind: BulkKind, listId: String? = nil, domain: String? = nil) {
        self.kind = kind
        self.listId = listId
        self.domain = domain
    }
}

/// api.UnsubscribeMethod: how `message.unsubscribe` would act.
public struct UnsubscribeMethod: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// RFC 8058 one-click POST by the daemon after a DKIM check.
    public static let oneClick: UnsubscribeMethod = "oneClick"
    /// The daemon queues an unsubscribe message in the account's outbox.
    public static let mailto: UnsubscribeMethod = "mailto"
    /// Only a web page; the client opens it after asking the user.
    public static let url: UnsubscribeMethod = "url"
}

/// api.UnsubscribeOffer: the best unsubscribe method of a message.
public struct UnsubscribeOffer: Codable, Sendable, Equatable {
    public var method: UnsubscribeMethod
    /// What the confirmation shows: the host of the URL (oneClick, url) or
    /// the address (mailto).
    public var target: String
    /// The https page to open; only for `.url`.
    public var url: String?
    /// Set when the user already unsubscribed from this list or sender.
    public var unsubscribedAt: Date?

    public init(method: UnsubscribeMethod, target: String, url: String? = nil, unsubscribedAt: Date? = nil) {
        self.method = method
        self.target = target
        self.url = url
        self.unsubscribedAt = unsubscribedAt
    }
}

/// api.Attachment: a MIME part of a message; metadata only, the bytes come
/// through `message.part`. `filename` is sanitised by the daemon.
public struct Attachment: Codable, Sendable, Equatable {
    public var partId: String
    public var filename: String
    public var contentType: String
    public var size: Int
    /// Referenced from the HTML body via cid:.
    public var inline: Bool
    public var contentId: String?
    /// The part's data is not stored on this device, only on the mail
    /// server (`Preferences.attachmentOfflineDays`); `message.download`
    /// fetches it. Set only once the body is fetched; name, type and size
    /// are those of the original part. Absent means false. Under
    /// `Preferences.neverStoreAttachments` it stays set after the download,
    /// which the daemon holds in memory only.
    public var remote: Bool?

    public init(
        partId: String, filename: String, contentType: String, size: Int, inline: Bool, contentId: String? = nil,
        remote: Bool? = nil
    ) {
        self.partId = partId
        self.filename = filename
        self.contentType = contentType
        self.size = size
        self.inline = inline
        self.contentId = contentId
        self.remote = remote
    }

    /// `remote` as Go reads it: absent is false.
    public var isRemote: Bool { remote == true }
}

/// api.Message: the full header view (`message.get`). Go embeds
/// `MessageSummary`, so on the wire its fields sit beside these; here they
/// are `summary`, and the coding flattens.
public struct Message: Codable, Sendable, Equatable {
    public var summary: MessageSummary
    public var cc: [Address]?
    public var bcc: [Address]?
    public var replyTo: [Address]?
    /// The Message-ID header, display only.
    public var rfcMessageId: String?
    public var inReplyTo: String?
    public var references: [String]?
    public var attachments: [Attachment]
    /// A curated subset chosen by the daemon (List-Unsubscribe, Precedence,
    /// Auto-Submitted, …); never the raw header block.
    public var headers: [String: String]?
    /// Present only when the List-Unsubscribe header offers a method the
    /// daemon can use (`message.unsubscribe`); never in the junk folder.
    public var unsubscribe: UnsubscribeOffer?
    /// The invitation card of a message with a calendar part
    /// (`message.get`, `message.download`); it takes the place of
    /// `MessageSummary.invitation` on the wire.
    public var invitation: InvitationCard?
    /// The message's record in each CRM account where it is saved
    /// (`message.get`, §4.17); nil when it is saved nowhere.
    public var crm: [CrmRecord]?
    /// The summary of the signature's verdict (`message.get`,
    /// `message.download`, §4.22): the header's badge. It takes the place
    /// of `MessageSummary.signature` on the wire; nil without a verdict.
    public var signature: SignatureSummary?

    public init(
        summary: MessageSummary, cc: [Address]? = nil, bcc: [Address]? = nil, replyTo: [Address]? = nil,
        rfcMessageId: String? = nil, inReplyTo: String? = nil, references: [String]? = nil,
        attachments: [Attachment] = [], headers: [String: String]? = nil, unsubscribe: UnsubscribeOffer? = nil,
        invitation: InvitationCard? = nil, crm: [CrmRecord]? = nil, signature: SignatureSummary? = nil
    ) {
        self.summary = summary
        self.cc = cc
        self.bcc = bcc
        self.replyTo = replyTo
        self.rfcMessageId = rfcMessageId
        self.inReplyTo = inReplyTo
        self.references = references
        self.attachments = attachments
        self.headers = headers
        self.unsubscribe = unsubscribe
        self.invitation = invitation
        self.crm = crm
        self.signature = signature
    }

    private enum CodingKeys: String, CodingKey {
        case cc, bcc, replyTo, rfcMessageId, inReplyTo, references, attachments, headers, unsubscribe, invitation, crm
        case signature
    }

    public init(from decoder: any Decoder) throws {
        summary = try MessageSummary(from: decoder)
        // The key holds the card here, not the summary the list carries.
        summary.invitation = nil
        summary.signature = nil
        let c = try decoder.container(keyedBy: CodingKeys.self)
        cc = try c.decodeIfPresent([Address].self, forKey: .cc)
        bcc = try c.decodeIfPresent([Address].self, forKey: .bcc)
        replyTo = try c.decodeIfPresent([Address].self, forKey: .replyTo)
        rfcMessageId = try c.decodeIfPresent(String.self, forKey: .rfcMessageId)
        inReplyTo = try c.decodeIfPresent(String.self, forKey: .inReplyTo)
        references = try c.decodeIfPresent([String].self, forKey: .references)
        attachments = try c.decodeIfPresent([Attachment].self, forKey: .attachments) ?? []
        headers = try c.decodeIfPresent([String: String].self, forKey: .headers)
        unsubscribe = try c.decodeIfPresent(UnsubscribeOffer.self, forKey: .unsubscribe)
        invitation = try c.decodeIfPresent(InvitationCard.self, forKey: .invitation)
        crm = try c.decodeIfPresent([CrmRecord].self, forKey: .crm)
        signature = try c.decodeIfPresent(SignatureSummary.self, forKey: .signature)
    }

    public func encode(to encoder: any Encoder) throws {
        var plain = summary
        plain.invitation = nil
        plain.signature = nil
        try plain.encode(to: encoder)
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encodeIfPresent(cc, forKey: .cc)
        try c.encodeIfPresent(bcc, forKey: .bcc)
        try c.encodeIfPresent(replyTo, forKey: .replyTo)
        try c.encodeIfPresent(rfcMessageId, forKey: .rfcMessageId)
        try c.encodeIfPresent(inReplyTo, forKey: .inReplyTo)
        try c.encodeIfPresent(references, forKey: .references)
        try c.encode(attachments, forKey: .attachments)
        try c.encodeIfPresent(headers, forKey: .headers)
        try c.encodeIfPresent(unsubscribe, forKey: .unsubscribe)
        try c.encodeIfPresent(invitation, forKey: .invitation)
        if let crm, !crm.isEmpty {
            try c.encode(crm, forKey: .crm)
        }
        try c.encodeIfPresent(signature, forKey: .signature)
    }
}

/// api.MessageListParams. `unreadOnly` is the deprecated spelling of
/// `filter: .unread`, honoured only while `filter` is absent.
public struct MessageListParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var folderId: FolderID
    public var page: Page
    public var sort: SortOrder?
    public var filter: MessageFilter?
    public var unreadOnly: Bool?
    /// Instead of `accountId` and `folderId` (both empty, which is what
    /// Go's zero value reads from `""`), lists the folders of this role of
    /// every enabled mail account in one page: the unified listing
    /// (docs/api.md §4.3, `Unified.messageParams`). Only a role of
    /// `UnifiedRoles` (inbox) is accepted. Left out when nil.
    public var unified: FolderRole?

    public init(
        accountId: AccountID, folderId: FolderID, page: Page = Page(), sort: SortOrder? = nil,
        filter: MessageFilter? = nil, unreadOnly: Bool? = nil, unified: FolderRole? = nil
    ) {
        self.accountId = accountId
        self.folderId = folderId
        self.page = page
        self.sort = sort
        self.filter = filter
        self.unreadOnly = unreadOnly
        self.unified = unified
    }
}

/// api.MessageListResult.
public struct MessageListResult: Codable, Sendable, Equatable {
    @NullAsEmpty public var messages: [MessageSummary]
    public var page: PageInfo
    /// The account's drafts that belong to the listed Drafts folder and
    /// have no row in it yet (saved a moment ago, their copy not uploaded or
    /// not read back), newest `updatedAt` first, at most
    /// `API.Limits.maxPendingDrafts`; only on the first page of a Drafts
    /// folder with the filter "all", nil otherwise and when there are none.
    /// They are not messages: no message.* method takes their ids
    /// (`PendingDraft`).
    public var drafts: [Draft]?

    public init(messages: [MessageSummary], page: PageInfo, drafts: [Draft]? = nil) {
        self.messages = messages
        self.page = page
        self.drafts = drafts
    }
}

/// api.MessageGetParams.
public struct MessageGetParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageId: MessageID

    public init(accountId: AccountID, messageId: MessageID) {
        self.accountId = accountId
        self.messageId = messageId
    }
}

/// api.MessageGetResult.
public struct MessageGetResult: Codable, Sendable, Equatable {
    public var message: Message

    public init(message: Message) {
        self.message = message
    }
}

/// api.MessageBodyParams. `remoteContent` overrides the stored preference
/// for this call only: `block` or `allow`; `knownSenders` is invalidArgument.
/// `trimQuoted` asks for the body without the quoted history under the new
/// text (the result's `quotedTrimmed` says whether any was cut); nil, never
/// false, asks for the whole body, so the key is left out. `foldQuoted`
/// keeps that history in the HTML, folded behind a toggle the view opens
/// in place (the result's `quotedFolded`); it wins over `trimQuoted` for
/// HTML, a body shown as text follows `trimQuoted`. nil, never false.
public struct MessageBodyParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageId: MessageID
    public var remoteContent: RemoteContentPolicy?
    public var trimQuoted: Bool?
    public var foldQuoted: Bool?

    public init(
        accountId: AccountID, messageId: MessageID, remoteContent: RemoteContentPolicy? = nil, trimQuoted: Bool? = nil,
        foldQuoted: Bool? = nil
    ) {
        self.accountId = accountId
        self.messageId = messageId
        self.remoteContent = remoteContent
        self.trimQuoted = trimQuoted == true ? true : nil
        self.foldQuoted = foldQuoted == true ? true : nil
    }
}

/// api.BlockedContent: what the sanitiser removed or neutralised, so the UI
/// can show an honest "N remote images blocked".
public struct BlockedContent: Codable, Sendable, Equatable {
    public var remoteImages: Int
    public var remoteStyles: Int
    public var remoteFonts: Int
    public var scripts: Int
    public var forms: Int
    public var eventHandlers: Int
    /// javascript:, data:text/html, vbscript:, …
    public var dangerousUrls: Int
    public var embeddedFrames: Int
    /// Heuristically detected 1×1 remote images.
    public var trackingPixels: Int

    public init(
        remoteImages: Int = 0, remoteStyles: Int = 0, remoteFonts: Int = 0, scripts: Int = 0, forms: Int = 0,
        eventHandlers: Int = 0, dangerousUrls: Int = 0, embeddedFrames: Int = 0, trackingPixels: Int = 0
    ) {
        self.remoteImages = remoteImages
        self.remoteStyles = remoteStyles
        self.remoteFonts = remoteFonts
        self.scripts = scripts
        self.forms = forms
        self.eventHandlers = eventHandlers
        self.dangerousUrls = dangerousUrls
        self.embeddedFrames = embeddedFrames
        self.trackingPixels = trackingPixels
    }

    /// Nothing was removed.
    public var isEmpty: Bool { self == BlockedContent() }
}

/// api.Link: a hyperlink of the body with its real destination, so the UI
/// can show where a link goes rather than what it says.
public struct Link: Codable, Sendable, Equatable {
    public var text: String
    /// Normalised absolute URL; only http(s) and mailto survive.
    public var href: String

    public init(text: String, href: String) {
        self.text = text
        self.href = href
    }
}

/// api.MessageBodyResult: the renderable content of a message. `html` is
/// always the sanitiser's output, a fragment for the webview's body with
/// cid: images rewritten to `malachi-cid:<accountId>/<messageId>/<partId>`;
/// it is still rendered only in a JavaScript-disabled webview under a strict
/// CSP (docs/security.md §3.2).
public struct MessageBodyResult: Codable, Sendable, Equatable {
    public var messageId: MessageID
    public var bodyState: BodyState
    public var hasHtml: Bool
    /// Absent when `hasHtml` is false or `htmlWithheld`.
    public var html: String?
    /// The HTML part could not be shown safely; `text` is still served.
    public var htmlWithheld: Bool?
    /// The plain text alternative, or text derived from the HTML.
    public var text: String
    public var blocked: BlockedContent
    @NullAsEmpty public var links: [Link]
    /// Content-IDs whose cid: references survived, to their part ids.
    public var inlineParts: [String: String]?
    /// How many pictures of `inlineParts` are kept on the mail server only
    /// and not available on this device now
    /// (`Preferences.neverStoreAttachments` leaves those of 100 KiB and
    /// more there): message.part answers partNotDownloaded for them until
    /// message.download has fetched the message, after which the body is
    /// asked for again. Absent means 0 (`remotePictureCount`).
    public var remotePictures: Int?
    /// The policy that was applied: `block` or `allow`, never `knownSenders`.
    /// A client offers to load images only under `block`.
    public var remoteContent: RemoteContentPolicy
    public var sanitizerVersion: String
    /// Asked with `trimQuoted`: the quoted history was cut, and everything
    /// above describes the body without it. Absent (an older daemon, or
    /// nothing to cut) is false (`isQuotedTrimmed`).
    public var quotedTrimmed: Bool?
    /// Asked with `foldQuoted`: the quoted history is in `html`, folded;
    /// `text` is what shows with the fold closed. Absent is false
    /// (`isQuotedFolded`).
    public var quotedFolded: Bool?
    /// Asked with `trimQuoted` and `foldQuoted`: the quoted history cut off
    /// a body shown as text, for the view to show under `text` in place.
    /// Absent when nothing was cut and for a body whose `html` shows.
    public var quotedText: String?

    public init(
        messageId: MessageID, bodyState: BodyState, hasHtml: Bool, html: String? = nil, htmlWithheld: Bool? = nil,
        text: String, blocked: BlockedContent = BlockedContent(), links: [Link] = [],
        inlineParts: [String: String]? = nil, remotePictures: Int? = nil, remoteContent: RemoteContentPolicy,
        sanitizerVersion: String, quotedTrimmed: Bool? = nil, quotedFolded: Bool? = nil,
        quotedText: String? = nil
    ) {
        self.messageId = messageId
        self.bodyState = bodyState
        self.hasHtml = hasHtml
        self.html = html
        self.htmlWithheld = htmlWithheld
        self.text = text
        self.blocked = blocked
        self.links = links
        self.inlineParts = inlineParts
        self.remotePictures = remotePictures
        self.remoteContent = remoteContent
        self.sanitizerVersion = sanitizerVersion
        self.quotedTrimmed = quotedTrimmed
        self.quotedFolded = quotedFolded
        self.quotedText = quotedText
    }

    /// `quotedTrimmed` as Go reads it: absent is false.
    public var isQuotedTrimmed: Bool { quotedTrimmed == true }

    /// `quotedFolded` as Go reads it: absent is false.
    public var isQuotedFolded: Bool { quotedFolded == true }

    /// `remotePictures` as Go reads it: absent is 0.
    public var remotePictureCount: Int { max(remotePictures ?? 0, 0) }
}

/// api.MessagePartParams: one MIME part by the `partId` an `Attachment`
/// carries and a `malachi-cid:` URL ends with.
public struct MessagePartParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageId: MessageID
    public var partId: String

    public init(accountId: AccountID, messageId: MessageID, partId: String) {
        self.accountId = accountId
        self.messageId = messageId
        self.partId = partId
    }
}

/// api.MessagePartResult: the decoded part, at most `API.Limits.maxAttachmentDataBytes`.
public struct MessagePartResult: Codable, Sendable, Equatable {
    public var partId: String
    public var contentType: String
    /// Sanitised, as in `Attachment`.
    public var filename: String
    public var size: Int
    public var data: Data

    public init(partId: String, contentType: String, filename: String, size: Int, data: Data) {
        self.partId = partId
        self.contentType = contentType
        self.filename = filename
        self.size = size
        self.data = data
    }
}

/// api.MessageEmbeddedParams: an attached message (message/rfc822 or *.eml)
/// of a stored message. `remoteContent` is resolved for the senders of the
/// containing message, not the attached one.
public struct MessageEmbeddedParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageId: MessageID
    public var partId: String
    public var remoteContent: RemoteContentPolicy?

    public init(accountId: AccountID, messageId: MessageID, partId: String, remoteContent: RemoteContentPolicy? = nil) {
        self.accountId = accountId
        self.messageId = messageId
        self.partId = partId
        self.remoteContent = remoteContent
    }
}

/// api.MessageEmbeddedResult: the attached message rendered read-only.
/// `message.summary.id`, `accountId` and `folderId` are the containing
/// message's; its cid: pictures are inlined as data: URIs (so
/// `body.inlineParts` is empty) and its attachments carry no `partId`.
public struct MessageEmbeddedResult: Codable, Sendable, Equatable {
    public var partId: String
    public var message: Message
    public var body: MessageBodyResult

    public init(partId: String, message: Message, body: MessageBodyResult) {
        self.partId = partId
        self.message = message
        self.body = body
    }
}

/// api.MessageDownloadParams: a stored message whose missing content (the
/// attachments kept on the server, or a body not downloaded yet) the daemon
/// fetches from the mail server now.
public struct MessageDownloadParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageId: MessageID

    public init(accountId: AccountID, messageId: MessageID) {
        self.accountId = accountId
        self.messageId = messageId
    }
}

/// api.MessageDownloadResult: the message as `message.get` reports it after
/// the download, no attachment `remote` any more, except under
/// `Preferences.neverStoreAttachments`, where the parts stay `remote` and
/// are served from the daemon's memory while it holds the message. Part
/// ids may differ from before on Microsoft 365 accounts, whose server
/// rebuilds the MIME: a client replaces the message it shows with this one.
public struct MessageDownloadResult: Codable, Sendable, Equatable {
    public var message: Message

    public init(message: Message) {
        self.message = message
    }
}

/// api.MessageUnsubscribeParams: the daemon re-reads the headers from the
/// stored message; the client sends no URL or address.
public struct MessageUnsubscribeParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageId: MessageID
    /// Absent for the offer's own method, or `.mailto` for the message's
    /// mailto: alternative after an `.unverified` answer (the user
    /// confirmed it); any other value is invalidArgument.
    public var method: UnsubscribeMethod?

    public init(accountId: AccountID, messageId: MessageID, method: UnsubscribeMethod? = nil) {
        self.accountId = accountId
        self.messageId = messageId
        self.method = method
    }
}

/// api.UnsubscribeOutcome: what `message.unsubscribe` did (an open enum).
public struct UnsubscribeOutcome: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// The one-click POST was accepted (Go `UnsubscribeDone`).
    public static let unsubscribed: UnsubscribeOutcome = "unsubscribed"
    /// The unsubscribe message is in the outbox.
    public static let queued: UnsubscribeOutcome = "queued"
    /// Nothing was sent; the offer is a web page (method url) the client
    /// opens in a browser (Go `UnsubscribeOpenURL`).
    public static let openUrl: UnsubscribeOutcome = "openUrl"
    /// Nothing was sent; the one-click request could not be verified
    /// (`mailto` names the message's mailto: alternative, if any). A
    /// one-click URL is never handed out (Go `UnsubscribeUnverified`).
    public static let unverified: UnsubscribeOutcome = "unverified"
}

/// api.MessageUnsubscribeResult.
public struct MessageUnsubscribeResult: Codable, Sendable, Equatable {
    public var outcome: UnsubscribeOutcome
    /// The https page for `.openUrl`.
    public var url: String?
    /// The address of the mailto: alternative for `.unverified`; absent
    /// when the message offers none.
    public var mailto: String?
    /// Set for `.unsubscribed` and `.queued`.
    public var unsubscribedAt: Date?

    public init(outcome: UnsubscribeOutcome, url: String? = nil, mailto: String? = nil, unsubscribedAt: Date? = nil) {
        self.outcome = outcome
        self.url = url
        self.mailto = mailto
        self.unsubscribedAt = unsubscribedAt
    }
}

/// api.MessageFlagParams: at most `API.Limits.maxMessageIDsPerCall` ids;
/// `deleted` in either list is invalidArgument (use `message.delete`).
public struct MessageFlagParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageIds: [MessageID]
    public var set: [Flag]?
    public var clear: [Flag]?

    public init(accountId: AccountID, messageIds: [MessageID], set: [Flag]? = nil, clear: [Flag]? = nil) {
        self.accountId = accountId
        self.messageIds = messageIds
        self.set = set
        self.clear = clear
    }
}

/// api.MessageMoveParams.
public struct MessageMoveParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageIds: [MessageID]
    public var targetFolderId: FolderID

    public init(accountId: AccountID, messageIds: [MessageID], targetFolderId: FolderID) {
        self.accountId = accountId
        self.messageIds = messageIds
        self.targetFolderId = targetFolderId
    }
}

/// api.MessageDeleteParams. `permanent` bypasses the Trash folder.
public struct MessageDeleteParams: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var messageIds: [MessageID]
    public var permanent: Bool?

    public init(accountId: AccountID, messageIds: [MessageID], permanent: Bool? = nil) {
        self.accountId = accountId
        self.messageIds = messageIds
        self.permanent = permanent
    }
}
