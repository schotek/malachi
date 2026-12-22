// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package settings

import (
	"encoding/json"
	"math"
	"slices"

	"github.com/diamondburned/gotk4/pkg/glib/v2"

	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/settingsync"
)

// Keys are the gschema's keys the store holds, sorted.
func Keys() []string {
	out := make([]string, 0, len(defaults))
	for k := range defaults {
		out = append(out, k)
	}
	slices.Sort(out)
	return out
}

// Value is a key's value by its type in the gschema: bool, int, string
// (an enum as its nick) or []string; false for a key the store does not
// hold.
func (s *Store) Value(key string) (any, bool) {
	like, ok := defaults[key]
	if !ok {
		return nil, false
	}
	switch like.(type) {
	case bool:
		return s.boolean(key), true
	case int:
		return s.integer(key), true
	case string:
		return s.str(key), true
	case []string:
		return s.strv(key), true
	}
	return nil, false
}

// SetValue writes a key's value by its type in the gschema (a number of
// an integer key may come as float64, as from JSON, when it is whole); a
// value of another type, outside the gschema's range or not of its enum
// is refused (false) and the key keeps its value.
func (s *Store) SetValue(key string, v any) bool {
	like, ok := defaults[key]
	if !ok {
		return false
	}
	v, ok = asTypeOf(v, like)
	if !ok {
		return false
	}
	if s.schema != nil {
		k := s.schema.Key(key)
		if k == nil || !k.RangeCheck(variantOf(v)) {
			return false
		}
	} else if valid := memoryChecks[key]; valid != nil && !valid(v) {
		return false
	}
	s.set(key, v)
	return true
}

func asTypeOf(v, like any) (any, bool) {
	switch like.(type) {
	case bool:
		b, ok := v.(bool)
		return b, ok
	case int:
		switch n := v.(type) {
		case int:
			return n, true
		case float64:
			if n != math.Trunc(n) || n < math.MinInt32 || n > math.MaxInt32 {
				return nil, false
			}
			return int(n), true
		}
		return nil, false
	case string:
		str, ok := v.(string)
		return str, ok
	case []string:
		switch l := v.(type) {
		case []string:
			return slices.Clone(l), true
		case []any:
			out := make([]string, 0, len(l))
			for _, e := range l {
				str, ok := e.(string)
				if !ok {
					return nil, false
				}
				out = append(out, str)
			}
			return out, true
		case nil:
			return []string{}, true
		}
	}
	return nil, false
}

func variantOf(v any) *glib.Variant {
	switch v := v.(type) {
	case bool:
		return glib.NewVariantBoolean(v)
	case int:
		return glib.NewVariantInt32(int32(v))
	case string:
		return glib.NewVariantString(v)
	case []string:
		return glib.NewVariantStrv(v)
	}
	return nil
}

// memoryChecks are the gschema's enums and ranges for the in-memory store
// (GSettings checks them itself).
var memoryChecks = map[string]func(any) bool{
	KeyMarkReadDelay:                  between(0, MarkReadDelayMax),
	KeyTextZoom:                       between(TextZoomMin, TextZoomMax),
	KeyTasksHideDoneDays:              between(0, TasksHideDoneDaysMax),
	KeyAssistantChatGPTConsentVersion: between(0, math.MaxInt32),
	KeyBoardChatGPTConsentVersion:     between(0, math.MaxInt32),
	KeyColorScheme:                    oneOf(ColorSchemeSystem, ColorSchemeLight, ColorSchemeDark),
	KeyDensity:                        oneOf(DensityComfortable, DensityCompact),
	KeySearchScope:                    oneOf(SearchFolder, SearchAccount, SearchAll),
	KeyAssistantTarget:                oneOf(assistant.Targets...),
	KeyAssistantModel:                 oneOf(assistant.Models...),
	KeyBoardTriageModel:               oneOf(assistant.Models...),
	KeyBoardDefaultStyle:              oneOf(BoardDefaultStyles...),
	KeyBoardStartMode:                 oneOf(BoardStartModes...),
	KeyCalendarView:                   oneOf(CalendarViews...),
	KeyContactsSuggestScope:           oneOf(ContactsSuggestScopes...),
}

func between(lo, hi int) func(any) bool {
	return func(v any) bool { n, ok := v.(int); return ok && n >= lo && n <= hi }
}

func oneOf[T ~string](nicks ...T) func(any) bool {
	return func(v any) bool {
		str, ok := v.(string)
		return ok && slices.Contains(nicks, T(str))
	}
}

// SyncValues is the store as the settings document of the sync group
// sees it (settingsync.Values): a value as JSON by its type in the
// gschema.
func (s *Store) SyncValues() settingsync.Values { return syncValues{s} }

type syncValues struct{ s *Store }

func (v syncValues) Get(key string) (json.RawMessage, bool) {
	val, ok := v.s.Value(key)
	if !ok {
		return nil, false
	}
	if l, isList := val.([]string); isList && l == nil {
		val = []string{}
	}
	raw, err := json.Marshal(val)
	return raw, err == nil
}

func (v syncValues) Set(key string, value json.RawMessage) bool {
	var val any
	if json.Unmarshal(value, &val) != nil {
		return false
	}
	return v.s.SetValue(key, val)
}

func (v syncValues) Watch(f func(key string)) (stop func()) {
	var removes []func()
	for _, k := range Keys() {
		removes = append(removes, v.s.OnChanged(k, func() { f(k) }))
	}
	return func() {
		for _, r := range removes {
			r()
		}
	}
}
