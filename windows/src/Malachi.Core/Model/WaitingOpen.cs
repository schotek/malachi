// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The results of ui/internal/pendingdraft/waiting.go WaitingOpens (open,
// account, single). Immutable.

using Malachi.Core.Api;

namespace Malachi.Core.Model;

/// <summary>What a click on the status bar's hint of waiting drafts does.</summary>
/// <param name="Account">The account of the newest draft.</param>
/// <param name="Open">The one draft to open in the compose window; null for several, whose Drafts folder in <paramref name="Account"/> is shown.</param>
public sealed record WaitingOpen(AccountId Account, Draft? Open);
