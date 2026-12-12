module github.com/schotek/malachi/ui/omarchygo

go 1.25.0

// The Calendar and the Board of the Omarchy client are the GTK client's
// own Go code (ui/internal/calendar, calendarctl, calendardata, board),
// linked into the Qt application as one C archive. The module path sits under the UI's, so that
// Go lets it import those internal packages; the local replaces keep both
// in this repository. Built with GOWORK=off: the go.work at the root would
// not take this module.
require (
	github.com/schotek/malachi/backend v0.0.0
	github.com/schotek/malachi/ui v0.0.0
)

// ChatGPT's token store (ui/internal/chatgpt storage.go) speaks to the
// Secret Service over D-Bus.
require github.com/godbus/dbus/v5 v5.1.0 // indirect

replace github.com/schotek/malachi/ui => ../../ui

replace github.com/schotek/malachi/backend => ../../backend
