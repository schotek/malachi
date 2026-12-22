// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package caldav

import (
	"context"
	"crypto/rand"
	"fmt"
	"net/http"
	"net/url"
	"strings"

	"github.com/schotek/malachi/backend/pkg/api"
)

// Get fetches one object (≤ api.MaxICSBytes; more is ErrTooLarge). A web
// page is not an object (serverError); 404/410 are a *StatusError
// (IsGone).
func (c *Client) Get(ctx context.Context, href string) (Object, error) {
	return c.get(ctx, href, "text/calendar", api.MaxICSBytes)
}

// get fetches one object of at most maxBytes.
func (c *Client) get(ctx context.Context, href, accept string, maxBytes int) (Object, error) {
	u, err := c.URL(href)
	if err != nil {
		return Object{}, err
	}
	a, err := c.do(ctx, request{method: http.MethodGet, url: u, accept: accept, limit: int64(maxBytes) + 64<<10})
	if err != nil {
		return Object{}, err
	}
	if ct := strings.ToLower(a.header.Get("Content-Type")); strings.HasPrefix(ct, "text/html") {
		return Object{}, api.NewError(api.CodeServerError, "caldav: the server answered with a web page")
	}
	if len(a.body) > maxBytes {
		return Object{}, fmt.Errorf("%w: object over %d bytes", ErrTooLarge, maxBytes)
	}
	return Object{Href: u.EscapedPath(), ETag: strongETag(a.header.Get("ETag")), Data: a.body, Status: http.StatusOK}, nil
}

// Put stores data (one iCalendar object, ≤ api.MaxICSBytes) at href.
// With etag "" it creates (If-None-Match: *; an existing object is 412),
// otherwise it replaces the version etag (If-Match; another version is
// 412, IsConflict). It returns the new ETag: the answer's, or, when the
// server sends none (or a weak one, RFC 4791 §5.3.4), the one of a
// following GET; "" when even that has none.
func (c *Client) Put(ctx context.Context, href string, data []byte, etag string) (string, error) {
	return c.put(ctx, href, data, etag, "text/calendar; charset=utf-8", api.MaxICSBytes, (*Client).Get)
}

// PutRead is Put that also returns the server's copy when it read one:
// stored is the object of the following GET when the answer named no
// strong ETag (the server may have rewritten what it stored, RFC 4791
// §5.3.4), nil when the answer's ETag is that of data as sent.
func (c *Client) PutRead(ctx context.Context, href string, data []byte, etag string) (newETag string, stored *Object, err error) {
	return c.putRead(ctx, href, data, etag, "text/calendar; charset=utf-8", api.MaxICSBytes, (*Client).Get)
}

// put is Put of one object of contentType, at most maxBytes; get reads it
// back when the answer has no strong ETag.
func (c *Client) put(ctx context.Context, href string, data []byte, etag, contentType string, maxBytes int,
	get func(*Client, context.Context, string) (Object, error)) (string, error) {
	tag, _, err := c.putRead(ctx, href, data, etag, contentType, maxBytes, get)
	return tag, err
}

// putRead is put returning the object get read back (nil when the
// answer had a strong ETag).
func (c *Client) putRead(ctx context.Context, href string, data []byte, etag, contentType string, maxBytes int,
	get func(*Client, context.Context, string) (Object, error)) (string, *Object, error) {
	if len(data) == 0 || len(data) > maxBytes {
		return "", nil, api.NewError(api.CodeInvalidArgument, "caldav: object empty or over %d bytes", maxBytes)
	}
	u, err := c.URL(href)
	if err != nil {
		return "", nil, err
	}
	h := map[string]string{"If-None-Match": "*"}
	if etag != "" {
		if cleanToken(etag, maxETagBytes) != etag {
			return "", nil, api.NewError(api.CodeInvalidArgument, "caldav: unusable etag")
		}
		h = map[string]string{"If-Match": etag}
	}
	a, err := c.do(ctx, request{
		method: http.MethodPut, url: u, body: data, headers: h,
		contentType: contentType,
	})
	if err != nil {
		return "", nil, err
	}
	if e := strongETag(a.header.Get("ETag")); e != "" {
		return e, nil, nil
	}
	o, err := get(c, ctx, u.String())
	if err != nil {
		return "", nil, err
	}
	return o.ETag, &o, nil
}

// Delete removes the object at href; with etag only that version
// (If-Match; another is 412). A missing object is a *StatusError
// (IsGone), which callers usually take as done.
func (c *Client) Delete(ctx context.Context, href, etag string) error {
	u, err := c.URL(href)
	if err != nil {
		return err
	}
	var h map[string]string
	if etag != "" {
		if cleanToken(etag, maxETagBytes) != etag {
			return api.NewError(api.CodeInvalidArgument, "caldav: unusable etag")
		}
		h = map[string]string{"If-Match": etag}
	}
	_, err = c.do(ctx, request{method: http.MethodDelete, url: u, headers: h})
	return err
}

// strongETag is a strong ETag header value, "" for none or a weak one.
func strongETag(v string) string {
	v = cleanToken(v, maxETagBytes)
	if strings.HasPrefix(v, "W/") {
		return ""
	}
	return v
}

// NewUID is the UID of a new event: a random UUID v4 in upper case,
// nothing derived from the user or the host.
func NewUID() string {
	var b [16]byte
	_, _ = rand.Read(b[:])
	b[6] = b[6]&0x0f | 0x40
	b[8] = b[8]&0x3f | 0x80
	return strings.ToUpper(fmt.Sprintf("%x-%x-%x-%x-%x", b[0:4], b[4:6], b[6:8], b[8:10], b[10:16]))
}

// ObjectHref is the href of a new object of collection: <collection>/<uid>.ics,
// the UID path-escaped.
func ObjectHref(collection, uid string) string {
	if !strings.HasSuffix(collection, "/") {
		collection += "/"
	}
	return collection + url.PathEscape(uid) + ".ics"
}
