// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package caldav

import (
	"context"
	"encoding/base64"
	"encoding/xml"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// Generic WebDAV file operations and plain requests of the client, for
// internal/webstore (a folder of a web storage). They keep the client's
// policy: credentials only to a trusted origin, redirects only within the
// origin (and under Options.PathPrefix), capped answers, the strict XML
// parser for multistatus. Unlike the CalDAV operations they take URLs
// built by the caller (a path of a web storage may be longer, escaped,
// than an href the CalDAV side accepts), and file bodies are streamed.

// StreamTimeout bounds one streamed request (PutFile, GetFile) with its
// body; the transport still bounds the wait for the answer's header.
const StreamTimeout = 30 * time.Minute

// confined reports whether u is at or under the client's PathPrefix (true
// without one).
func (c *Client) confined(u *url.URL) bool {
	if c.prefix == "" {
		return true
	}
	p := u.Path
	if hasDotSegment(p) {
		return false
	}
	return p == c.prefix || p == c.prefix+"/" || strings.HasPrefix(p, c.prefix+"/")
}

// hasDotSegment reports a "." or ".." segment of a decoded path.
func hasDotSegment(p string) bool {
	for _, seg := range strings.Split(p, "/") {
		if seg == "." || seg == ".." {
			return true
		}
	}
	return false
}

// checkURL is the rule of a caller's URL: http(s), a host, no user info,
// no query or fragment, no dot segments.
func checkURL(u *url.URL) error {
	if u == nil || (u.Scheme != "https" && u.Scheme != "http") || u.Host == "" || u.User != nil ||
		u.RawQuery != "" || u.Fragment != "" || u.Opaque != "" || hasDotSegment(u.Path) || !strings.HasPrefix(u.Path, "/") {
		return api.NewError(api.CodeInvalidArgument, "caldav: unusable URL")
	}
	return nil
}

// RawRequest is one plain request (Raw): a JSON or form endpoint of the
// server beside its WebDAV tree. URL may carry a query.
type RawRequest struct {
	Method      string
	URL         *url.URL
	Body        []byte
	ContentType string
	Accept      string
	Headers     map[string]string
	// Limit caps the body of a 2xx answer (0 = 1 MiB; more is
	// ErrTooLarge).
	Limit int64
	// Anonymous sends no credentials (and may go to any origin: the
	// caller checks it).
	Anonymous bool
	// NoRedirect returns a 3xx answer as it is.
	NoRedirect bool
}

// RawAnswer is the answer of Raw, read in full.
type RawAnswer struct {
	Status int
	Header http.Header
	Body   []byte
	URL    *url.URL // after redirects
}

// Raw runs one plain request with the client's policy. A non-2xx answer
// is a *StatusError (its status in Status).
func (c *Client) Raw(ctx context.Context, rq RawRequest) (*RawAnswer, error) {
	if rq.URL == nil || (rq.URL.Scheme != "https" && rq.URL.Scheme != "http") || rq.URL.Host == "" || rq.URL.User != nil ||
		hasDotSegment(rq.URL.Path) {
		return nil, api.NewError(api.CodeInvalidArgument, "caldav: unusable URL")
	}
	limit := rq.Limit
	if limit <= 0 {
		limit = 1 << 20
	}
	a, err := c.do(ctx, request{
		method: rq.Method, url: rq.URL, body: rq.Body, contentType: rq.ContentType, accept: rq.Accept,
		headers: rq.Headers, limit: limit, anonymous: rq.Anonymous, noRedirect: rq.NoRedirect,
	})
	if err != nil {
		return nil, err
	}
	return &RawAnswer{Status: a.status, Header: a.header, Body: a.body, URL: a.url}, nil
}

// PropfindURL is Propfind of a URL the caller built (depth 0 or 1). The
// responses are those on the request's origin; the caller checks their
// paths.
func (c *Client) PropfindURL(ctx context.Context, u *url.URL, depth int, props ...xml.Name) ([]Response, error) {
	if err := checkURL(u); err != nil {
		return nil, err
	}
	ms, err := c.propfind(ctx, u, depth, props)
	if err != nil {
		return nil, err
	}
	return ms.Responses, nil
}

// Mkcol creates the collection u (MKCOL). An existing resource is a
// *StatusError 405; a missing parent 409.
func (c *Client) Mkcol(ctx context.Context, u *url.URL) error {
	if err := checkURL(u); err != nil {
		return err
	}
	_, err := c.do(ctx, request{method: "MKCOL", url: u})
	return err
}

// DeleteURL removes the resource u (a file, or a collection with what is
// in it). A missing resource is a *StatusError (IsGone).
func (c *Client) DeleteURL(ctx context.Context, u *url.URL) error {
	if err := checkURL(u); err != nil {
		return err
	}
	_, err := c.do(ctx, request{method: http.MethodDelete, url: u})
	return err
}

// PutFile stores size bytes of r at u (PUT, streamed, never retried and
// never redirected). contentType "" is application/octet-stream. It
// returns the answer's strong ETag, "" without one.
func (c *Client) PutFile(ctx context.Context, u *url.URL, r io.Reader, size int64, contentType string) (string, error) {
	if err := checkURL(u); err != nil {
		return "", err
	}
	if size < 0 || r == nil {
		return "", api.NewError(api.CodeInvalidArgument, "caldav: a file needs a size and a body")
	}
	if contentType == "" {
		contentType = "application/octet-stream"
	}
	h, _, err := c.stream(ctx, http.MethodPut, u, io.LimitReader(r, size), size, contentType, nil, 0)
	if err != nil {
		return "", err
	}
	return strongETag(h.Get("ETag")), nil
}

// GetFile copies the file at u into w, at most limit bytes (more is
// ErrTooLarge, after up to limit bytes were written: the caller discards
// what it got on any error). Redirects are followed within the origin and
// the prefix. It returns the bytes written.
func (c *Client) GetFile(ctx context.Context, u *url.URL, w io.Writer, limit int64) (int64, error) {
	if err := checkURL(u); err != nil {
		return 0, err
	}
	if w == nil || limit <= 0 {
		return 0, api.NewError(api.CodeInvalidArgument, "caldav: a download needs a writer and a limit")
	}
	_, n, err := c.stream(ctx, http.MethodGet, u, nil, -1, "", w, limit)
	return n, err
}

// authorization is the Basic header of the client's credentials.
func (c *Client) authorization(ctx context.Context) (string, error) {
	if c.password == nil {
		return "", api.NewError(api.CodeAuthRequired, "caldav: no password")
	}
	pw, err := c.password(ctx)
	if err != nil {
		return "", err
	}
	if pw == "" {
		return "", api.NewError(api.CodeAuthRequired, "caldav: no password")
	}
	return "Basic " + base64.StdEncoding.EncodeToString([]byte(c.username+":"+pw)), nil
}

// stream runs one request whose body (PUT) or answer (GET into w) is not
// held in memory. A request with a body is never redirected; a GET
// follows redirects within the origin and the prefix.
func (c *Client) stream(ctx context.Context, method string, u *url.URL, body io.Reader, size int64, contentType string,
	w io.Writer, limit int64) (http.Header, int64, error) {
	if !c.trusted(u) {
		return nil, 0, ErrOtherOrigin
	}
	if !c.confined(u) {
		return nil, 0, ErrOutsidePrefix
	}
	select {
	case c.sem <- struct{}{}:
	case <-ctx.Done():
		return nil, 0, classifyTransport(ctx, ctx.Err())
	}
	defer func() { <-c.sem }()
	auth, err := c.authorization(ctx)
	if err != nil {
		return nil, 0, err
	}
	rctx, cancel := context.WithTimeout(ctx, StreamTimeout)
	defer cancel()
	first := u
	for hop := 0; ; hop++ {
		req, err := http.NewRequestWithContext(rctx, method, u.String(), body)
		if err != nil {
			return nil, 0, api.NewError(api.CodeInvalidArgument, "caldav: bad request")
		}
		if body != nil {
			req.ContentLength = size
			if size == 0 {
				req.Body = http.NoBody
			}
			req.GetBody = nil
			req.Header.Set("Content-Type", contentType)
		}
		req.Header.Set("User-Agent", c.userAgent)
		if c.trusted(u) {
			req.Header.Set("Authorization", auth)
		}
		resp, err := c.http.Do(req)
		if err != nil {
			return nil, 0, classifyTransport(ctx, err)
		}
		if resp.TLS != nil && len(resp.TLS.PeerCertificates) > 0 {
			c.mu.Lock()
			c.peerCert = resp.TLS.PeerCertificates[0]
			c.mu.Unlock()
		}
		if isRedirect(resp.StatusCode) && body == nil {
			loc := resp.Header.Get("Location")
			drain(resp)
			if hop >= MaxRedirects {
				return nil, 0, api.NewError(api.CodeServerError, "caldav: too many redirects")
			}
			next, err := u.Parse(loc)
			if loc == "" || err != nil || next.Host == "" || next.User != nil {
				return nil, 0, api.NewError(api.CodeServerError, "caldav: redirect without a usable location")
			}
			if !sameOrigin(next, first) {
				return nil, 0, api.NewError(api.CodeServerError, "caldav: redirect to another server refused")
			}
			if !c.confined(next) {
				return nil, 0, ErrOutsidePrefix
			}
			next.Fragment, next.RawFragment = "", ""
			u = next
			continue
		}
		if resp.StatusCode < 200 || resp.StatusCode > 299 {
			data, rerr := readBody(ctx, resp, maxErrorBody, false)
			if rerr != nil {
				return nil, 0, rerr
			}
			return nil, 0, c.statusError(method, &answer{status: resp.StatusCode, header: resp.Header, body: data, url: u})
		}
		if w == nil {
			drain(resp)
			return resp.Header, 0, nil
		}
		defer resp.Body.Close()
		if resp.ContentLength > limit {
			return nil, 0, fmt.Errorf("%w: %d bytes announced", ErrTooLarge, resp.ContentLength)
		}
		n, err := io.Copy(w, io.LimitReader(resp.Body, limit))
		if err != nil {
			return nil, n, classifyTransport(ctx, err)
		}
		if n == limit {
			var one [1]byte
			if _, err := io.ReadFull(resp.Body, one[:]); err == nil {
				return nil, n, fmt.Errorf("%w: over %d bytes", ErrTooLarge, limit)
			}
		}
		return resp.Header, n, nil
	}
}
