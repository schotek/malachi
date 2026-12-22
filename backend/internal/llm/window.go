// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package llm

import (
	"context"
	"encoding/json"
	"fmt"
	"net/http"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// A compatible server may cut a request that does not fit the model's
// context window instead of refusing it: Ollama keeps num_ctx tokens
// (4096 by default) and answers as if nothing happened, so the model
// never sees the end of the prompt, the tools or the mail. The answer's
// prompt_tokens then stand at the window. The daemon cannot tell that
// from the answer alone, so after a call whose prompt is large enough it
// asks the server once for the window of the loaded model (Ollama's
// /api/ps) and fails the call when the prompt filled it.
const (
	// windowCheckTokens is the smallest prompt worth the check: no
	// server cuts to a window below it.
	windowCheckTokens = 1024
	// windowSlack is how close to the window a prompt counts as cut
	// (Ollama counts a few template tokens more than it keeps).
	windowSlack = 16
	// windowTimeout bounds the question for the window.
	windowTimeout = 5 * time.Second
	// maxWindowBytes bounds its answer.
	maxWindowBytes = 256 << 10
)

// checkWindow fails a call of model whose prompt (prompt_tokens) filled
// the model's context window, when the server reports that window.
func (o *openaiCompat) checkWindow(ctx context.Context, model string, prompt int64) error {
	if prompt < windowCheckTokens {
		return nil
	}
	window := o.contextWindow(ctx, model)
	if window <= 0 || prompt < int64(window-windowSlack) {
		return nil
	}
	return &Error{
		Class:         api.FailurePromptTruncated,
		ContextWindow: window,
		Message:       fmt.Sprintf("the server cut the prompt to the model's context window (%d of %d tokens)", prompt, window),
	}
}

// contextWindow is the context window of model the server reports, 0
// when it reports none; asked once per Provider and model, and never
// again after a server that does not answer the question.
func (o *openaiCompat) contextWindow(ctx context.Context, model string) int {
	o.windowsMu.Lock()
	defer o.windowsMu.Unlock()
	if o.noWindows {
		return 0
	}
	if w, ok := o.windows[model]; ok {
		return w
	}
	loaded, ok := o.loadedWindows(ctx)
	if !ok {
		o.noWindows = true
		return 0
	}
	if o.windows == nil {
		o.windows = map[string]int{}
	}
	w := windowOf(loaded, model)
	o.windows[model] = w
	return w
}

// psModel is a model of Ollama's GET /api/ps.
type psModel struct {
	Name          string `json:"name"`
	Model         string `json:"model"`
	ContextLength int    `json:"context_length"`
}

// loadedWindows asks GET /api/ps beside the "/v1" of the base URL (the
// same server; only a base URL that ends in /v1 has such a place); false
// when the server does not answer it with the list.
func (o *openaiCompat) loadedWindows(ctx context.Context) ([]psModel, bool) {
	root, ok := strings.CutSuffix(o.base, "/v1")
	if !ok {
		return nil, false
	}
	ctx, cancel := context.WithTimeout(ctx, windowTimeout)
	defer cancel()
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, root+"/api/ps", nil)
	if err != nil {
		return nil, false
	}
	req.Header.Set("User-Agent", o.cfg.UserAgent)
	req.Header.Set("Accept", "application/json")
	for k, v := range o.headers() {
		req.Header.Set(k, v)
	}
	resp, err := o.http.Do(req)
	if err != nil {
		return nil, false
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK || !isJSON(resp) {
		return nil, false
	}
	body, err := boundedBody(resp.Body, maxWindowBytes)
	if err != nil {
		return nil, false
	}
	var ps struct {
		Models *[]psModel `json:"models"`
	}
	if json.Unmarshal(body, &ps) != nil || ps.Models == nil {
		return nil, false
	}
	return *ps.Models, true
}

// windowOf is the window of model among loaded: by its name or its
// model, an untagged name standing for ":latest".
func windowOf(loaded []psModel, model string) int {
	want := withTag(model)
	for _, m := range loaded {
		if (withTag(m.Name) == want || withTag(m.Model) == want) && m.ContextLength > 0 {
			return m.ContextLength
		}
	}
	return 0
}

// withTag is an Ollama model name with its tag (":latest" when none).
func withTag(name string) string {
	if name == "" || strings.Contains(name[strings.LastIndex(name, "/")+1:], ":") {
		return name
	}
	return name + ":latest"
}
