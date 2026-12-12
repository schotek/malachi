// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package assistant

import "strings"

// Events the panel's assistant proposed (propose_event; docs/api.md
// §4.18, docs/plans/assistant-event-proposals.md). The panel shows each
// proposal as a card; its texts are ui/internal/calendar's
// (ProposalCard), the proposal itself the daemon's
// (assistant.eventProposalGet), never the result's words.

// The head of a propose_event result,
// backend/cmd/malachi-mcp/mcpbridge/tools_events.go:
// "event proposal <id> is pending: …".
const (
	eventProposalHead = "event proposal "
	eventProposalTail = " is pending:"
)

// ParseEventProposalResult reads the proposal a propose_event result
// names, like ParseProposalResult: only the first line, only with the
// bridge's exact head, an id of ASCII letters, digits, "_" and "-" (the
// daemon's ids are "ep_" and hex).
func ParseEventProposalResult(text string) (string, bool) {
	line, _, _ := strings.Cut(text, "\n")
	rest, ok := strings.CutPrefix(line, eventProposalHead)
	if !ok {
		return "", false
	}
	id, rest, ok := strings.Cut(rest, eventProposalTail)
	if !ok || !proposalID(id) || (rest != "" && rest[0] != ' ') {
		return "", false
	}
	return id, true
}

// proposalID: 1 to 64 ASCII letters, digits, "_" or "-".
func proposalID(s string) bool {
	if s == "" || len(s) > 64 {
		return false
	}
	for _, r := range s {
		if !(r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' || r == '_' || r == '-') {
			return false
		}
	}
	return true
}
