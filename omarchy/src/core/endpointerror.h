// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of EndpointErrorText and tlsReasonText of ui/internal/widget/rpc.go.
//
// The sentence for one endpoint of account.test, and for why an account
// is offline or in error (the status line's tooltip, Preferences →
// Accounts). The daemon's message is technical English and only ever a
// trailing detail. Plain text.
#pragma once

#include "core/apierror.h"
#include "core/catalog.h"

#include <optional>

namespace malachi {

// No error is "Failed".
QString endpointErrorText(const std::optional<ApiError> &error, const Catalog &catalog);

// The sentence for the reason of a tlsError's details; "" when the error
// carries none, or for a handshake failure (the callers' general sentence
// describes it). A reason this client does not know reads as "other".
QString tlsReasonText(const ApiError &error, const Catalog &catalog);

} // namespace malachi
