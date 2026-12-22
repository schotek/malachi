// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package syncgroup

import (
	"bytes"
	"context"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"strconv"
	"strings"
	"time"

	"github.com/klauspost/compress/zstd"
	"golang.org/x/crypto/argon2"
	"golang.org/x/crypto/chacha20poly1305"
	"golang.org/x/crypto/hkdf"
	"golang.org/x/text/unicode/norm"

	"github.com/schotek/malachi/backend/internal/webstore"
)

// KDF is how the password becomes the key that wraps the group key.
// Only argon2id; the bounds keep a hostile group.json from asking for
// gigabytes or hours.
type KDF struct {
	Alg       string `json:"alg"`
	Salt      []byte `json:"salt"`
	Time      uint32 `json:"t"`
	MemoryKiB uint32 `json:"m"`
	Threads   uint8  `json:"p"`
}

// DefaultKDF is what a new group uses (desktop and phone alike).
var DefaultKDF = KDF{Alg: "argon2id", Time: 3, MemoryKiB: 64 << 10, Threads: 1}

// Bounds of a KDF read from a group file.
const (
	minKDFMemoryKiB = 8 << 10
	maxKDFMemoryKiB = 1 << 20
	maxKDFTime      = 10
	maxKDFThreads   = 4
	minSalt         = 16
	maxSalt         = 64
)

func (k KDF) check() error {
	if k.Alg != "argon2id" || k.Time < 1 || k.Time > maxKDFTime ||
		k.MemoryKiB < minKDFMemoryKiB || k.MemoryKiB > maxKDFMemoryKiB ||
		k.Threads < 1 || k.Threads > maxKDFThreads ||
		len(k.Salt) < minSalt || len(k.Salt) > maxSalt {
		return fmt.Errorf("%w: unusable kdf", ErrCorrupt)
	}
	return nil
}

// GroupFile is group.json: public, read before the password is known.
type GroupFile struct {
	Format  int       `json:"format"`
	GroupID string    `json:"groupId"` // 32 lower-case hex
	KDF     KDF       `json:"kdf"`
	Wrapped []byte    `json:"wrappedKey"` // nonce ‖ sealed group key
	Created time.Time `json:"created"`
}

const (
	keyBytes     = 32
	wrappedBytes = chacha20poly1305.NonceSizeX + keyBytes + chacha20poly1305.Overhead
)

// ParseGroupFile reads group.json strictly.
func ParseGroupFile(b []byte) (GroupFile, error) {
	var g GroupFile
	if len(b) > MaxGroupFileBytes {
		return g, ErrTooLarge
	}
	if err := json.Unmarshal(b, &g); err != nil {
		return GroupFile{}, fmt.Errorf("%w: group file: %v", ErrCorrupt, err)
	}
	if g.Format > Format {
		return GroupFile{}, ErrFormat
	}
	if g.Format != Format || !validID(g.GroupID) || len(g.Wrapped) != wrappedBytes {
		return GroupFile{}, fmt.Errorf("%w: group file", ErrCorrupt)
	}
	if err := g.KDF.check(); err != nil {
		return GroupFile{}, err
	}
	return g, nil
}

// Key is an unlocked group: the group key and the keys derived from it.
// Bytes is what the daemon keeps in the keyring (never the password).
type Key struct {
	group string
	raw   [keyBytes]byte
	file  [keyBytes]byte
	tag   [keyBytes]byte
}

// GroupID names the group the key belongs to.
func (k *Key) GroupID() string { return k.group }

// Bytes is the group key, to keep (KeyFromBytes).
func (k *Key) Bytes() []byte { return append([]byte(nil), k.raw[:]...) }

// KeyFromBytes rebuilds a key kept with Bytes.
func KeyFromBytes(groupID string, raw []byte) (*Key, error) {
	if !validID(groupID) || len(raw) != keyBytes {
		return nil, fmt.Errorf("%w: key", ErrCorrupt)
	}
	k := &Key{group: groupID}
	copy(k.raw[:], raw)
	derive(k)
	return k, nil
}

func derive(k *Key) {
	for _, d := range []struct {
		info string
		out  *[keyBytes]byte
	}{{"malachi-sync file v1", &k.file}, {"malachi-sync account tag v1", &k.tag}} {
		r := hkdf.New(sha256.New, k.raw[:], []byte(k.group), []byte(d.info))
		if _, err := io.ReadFull(r, d.out[:]); err != nil {
			panic(err) // hkdf never fails for 32 bytes
		}
	}
}

// normPassword is the password as bytes: NFC, so one typed on another
// system (another normalisation of the same letters) still opens.
func normPassword(p string) []byte { return []byte(norm.NFC.String(p)) }

func kek(password string, k KDF) []byte {
	return argon2.IDKey(normPassword(password), k.Salt, k.Time, k.MemoryKiB, k.Threads, keyBytes)
}

func wrapAAD(groupID string) []byte { return []byte("malachi-sync group key v1\x00" + groupID) }

// NewGroup makes a group: a random id and key, wrapped with password.
func NewGroup(rand io.Reader, password string, kdf KDF, now time.Time) (GroupFile, *Key, error) {
	if password == "" {
		return GroupFile{}, nil, fmt.Errorf("syncgroup: a password is required")
	}
	id, err := randomID(rand)
	if err != nil {
		return GroupFile{}, nil, err
	}
	k := &Key{group: id}
	if _, err := io.ReadFull(rand, k.raw[:]); err != nil {
		return GroupFile{}, nil, err
	}
	derive(k)
	g := GroupFile{Format: Format, GroupID: id, KDF: kdf, Created: now.UTC().Truncate(time.Second)}
	if g.Wrapped, g.KDF.Salt, err = wrap(rand, k, password, kdf); err != nil {
		return GroupFile{}, nil, err
	}
	if err := g.KDF.check(); err != nil {
		return GroupFile{}, nil, err
	}
	return g, k, nil
}

func wrap(rand io.Reader, k *Key, password string, kdf KDF) (wrapped, salt []byte, err error) {
	salt = make([]byte, minSalt)
	if _, err := io.ReadFull(rand, salt); err != nil {
		return nil, nil, err
	}
	kdf.Salt = salt
	aead, err := chacha20poly1305.NewX(kek(password, kdf))
	if err != nil {
		return nil, nil, err
	}
	nonce := make([]byte, aead.NonceSize(), wrappedBytes)
	if _, err := io.ReadFull(rand, nonce); err != nil {
		return nil, nil, err
	}
	return aead.Seal(nonce, nonce, k.raw[:], wrapAAD(k.group)), salt, nil
}

// Unlock unwraps the group key with password.
func Unlock(g GroupFile, password string) (*Key, error) {
	if err := g.KDF.check(); err != nil {
		return nil, err
	}
	if len(g.Wrapped) != wrappedBytes || !validID(g.GroupID) {
		return nil, fmt.Errorf("%w: group file", ErrCorrupt)
	}
	aead, err := chacha20poly1305.NewX(kek(password, g.KDF))
	if err != nil {
		return nil, err
	}
	n := aead.NonceSize()
	raw, err := aead.Open(nil, g.Wrapped[:n], g.Wrapped[n:], wrapAAD(g.GroupID))
	if err != nil {
		return nil, ErrWrongPassword
	}
	return KeyFromBytes(g.GroupID, raw)
}

// Rewrap is g with the key wrapped by a new password (a new salt, the
// same cost); files of the group stay as they are.
func Rewrap(rand io.Reader, g GroupFile, k *Key, password string) (GroupFile, error) {
	if password == "" {
		return GroupFile{}, fmt.Errorf("syncgroup: a password is required")
	}
	if k.group != g.GroupID {
		return GroupFile{}, fmt.Errorf("syncgroup: the key is of another group")
	}
	out := g
	out.KDF.Alg = DefaultKDF.Alg
	var err error
	if out.Wrapped, out.KDF.Salt, err = wrap(rand, k, password, out.KDF); err != nil {
		return GroupFile{}, err
	}
	return out, nil
}

// AccountTag names an account across instances without its address:
// HMAC of its kind, address and realm (store.RealmOf) under the group.
func (k *Key) AccountTag(kind, email, realm string) string {
	m := hmac.New(sha256.New, k.tag[:])
	m.Write([]byte(kind + "\x00" + strings.ToLower(strings.TrimSpace(email)) + "\x00" + realm))
	return hex.EncodeToString(m.Sum(nil)[:16])
}

// --- sealed files -----------------------------------------------------------

var sealMagic = []byte("MSY\x01")

func fileAAD(group, device, path string, seq uint64) []byte {
	return []byte("malachi-sync file v1\x00" + group + "\x00" + device + "\x00" + path + "\x00" + strconv.FormatUint(seq, 10))
}

var zEncoder, _ = zstd.NewWriter(nil, zstd.WithEncoderConcurrency(1), zstd.WithEncoderLevel(zstd.SpeedDefault))

// Seal compresses and encrypts plain for path of device; seq is the
// file's sequence number (a segment's first op, a snapshot's number, 0
// for a head). Opening it under any other group, device, path or seq
// fails.
func (k *Key) Seal(rand io.Reader, device, path string, seq uint64, plain []byte) ([]byte, error) {
	aead, err := chacha20poly1305.NewX(k.file[:])
	if err != nil {
		return nil, err
	}
	z := zEncoder.EncodeAll(plain, nil)
	out := make([]byte, 0, len(sealMagic)+aead.NonceSize()+len(z)+aead.Overhead())
	out = append(out, sealMagic...)
	nonce := make([]byte, aead.NonceSize())
	if _, err := io.ReadFull(rand, nonce); err != nil {
		return nil, err
	}
	out = append(out, nonce...)
	return aead.Seal(out, nonce, z, fileAAD(k.group, device, path, seq)), nil
}

// Open is Seal's reverse; plain is capped at limit bytes.
func (k *Key) Open(device, path string, seq uint64, sealed []byte, limit int64) ([]byte, error) {
	aead, err := chacha20poly1305.NewX(k.file[:])
	if err != nil {
		return nil, err
	}
	head := len(sealMagic) + aead.NonceSize()
	if len(sealed) < head+aead.Overhead() || !bytes.Equal(sealed[:len(sealMagic)], sealMagic) {
		return nil, fmt.Errorf("%w: not a sealed file", ErrCorrupt)
	}
	z, err := aead.Open(nil, sealed[len(sealMagic):head], sealed[head:], fileAAD(k.group, device, path, seq))
	if err != nil {
		return nil, fmt.Errorf("%w: authentication failed", ErrCorrupt)
	}
	d, err := zstd.NewReader(bytes.NewReader(z), zstd.WithDecoderConcurrency(1),
		zstd.WithDecoderMaxMemory(uint64(limit)+1), zstd.WithDecoderMaxWindow(8<<20))
	if err != nil {
		return nil, err
	}
	defer d.Close()
	plain, err := io.ReadAll(io.LimitReader(d, limit+1))
	if err != nil {
		return nil, fmt.Errorf("%w: %v", ErrCorrupt, err)
	}
	if int64(len(plain)) > limit {
		return nil, ErrTooLarge
	}
	return plain, nil
}

// --- group file on the storage ----------------------------------------------

// CreateGroup makes a group in files' GroupDir, unless one is there.
func CreateGroup(ctx context.Context, files Files, rand io.Reader, password string, kdf KDF, now time.Time) (GroupFile, *Key, error) {
	switch _, err := LoadGroup(ctx, files); {
	case err == nil:
		return GroupFile{}, nil, ErrGroupExists
	case err != ErrNoGroup:
		return GroupFile{}, nil, err
	}
	g, k, err := NewGroup(rand, password, kdf, now)
	if err != nil {
		return GroupFile{}, nil, err
	}
	if err := files.MakeDirAll(ctx, devicesDir()); err != nil {
		return GroupFile{}, nil, err
	}
	return g, k, putGroup(ctx, files, g)
}

// ReplaceGroup makes a new group in place of the one in files' GroupDir:
// every instance's folder and the group file go, and a group with a new
// key and id is written. The other instances find another group there and
// have to join it again (with the new password).
func ReplaceGroup(ctx context.Context, files Files, rand io.Reader, password string, kdf KDF, now time.Time) (GroupFile, *Key, error) {
	g, k, err := NewGroup(rand, password, kdf, now)
	if err != nil {
		return GroupFile{}, nil, err
	}
	ids, err := ListDevices(ctx, files)
	if err != nil && err != ErrNoGroup {
		return GroupFile{}, nil, err
	}
	for _, id := range ids {
		if err := files.Delete(ctx, deviceDir(id)); err != nil && !IsMissing(err) {
			return GroupFile{}, nil, err
		}
	}
	if err := files.MakeDirAll(ctx, devicesDir()); err != nil {
		return GroupFile{}, nil, err
	}
	return g, k, putGroup(ctx, files, g)
}

// LoadGroup reads group.json; ErrNoGroup when there is none.
func LoadGroup(ctx context.Context, files Files) (GroupFile, error) {
	var buf bytes.Buffer
	if _, err := files.Get(ctx, groupFilePath(), &buf, MaxGroupFileBytes); err != nil {
		if webstore.IsNotFound(err) {
			return GroupFile{}, ErrNoGroup
		}
		return GroupFile{}, err
	}
	return ParseGroupFile(buf.Bytes())
}

// ChangePassword wraps the group key with a new password in group.json.
// Other instances keep their unlocked key until it expires; then they
// need the new password.
func ChangePassword(ctx context.Context, files Files, rand io.Reader, g GroupFile, k *Key, password string) (GroupFile, error) {
	ng, err := Rewrap(rand, g, k, password)
	if err != nil {
		return GroupFile{}, err
	}
	return ng, putGroup(ctx, files, ng)
}

func putGroup(ctx context.Context, files Files, g GroupFile) error {
	b, err := json.MarshalIndent(g, "", "  ")
	if err != nil {
		return err
	}
	return files.Put(ctx, groupFilePath(), bytes.NewReader(b), int64(len(b)))
}
