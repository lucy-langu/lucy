# String API additions in Lucy 2.1.0

Lucy strings are UTF-8. `length`, `chars`, `slice`, `char_at`, `index_of`, and `last_index_of` operate on Unicode code points, not bytes. These APIs do not claim grapheme-cluster segmentation.

```lucy
let letters = "Nima".chars()       # ["N", "i", "m", "a"]
let bytes = "Nima".bytes()         # UTF-8 byte values
let lines = "one\ntwo".lines()
let words = "one two".words()
```

| Method | Contract |
|---|---|
| `chars()` / `to_chars()` | Array of UTF-8 code-point strings |
| `bytes()` | Array of unsigned UTF-8 byte values |
| `byte_length()` | Number of UTF-8 bytes |
| `is_blank?()` | True when the string contains only ASCII whitespace or is empty |
| `is_ascii?()` | True when every byte is ASCII |
| `count(text)` | Number of non-overlapping occurrences; empty search text is rejected |
| `last_index_of(text)` | Last match position in Unicode code points, or `nil` |
| `lines()` | Lines without newline terminators; a final newline does not create an extra empty line |
| `words()` | Whitespace-separated non-empty tokens |
| `remove_prefix(text)` / `remove_suffix(text)` | Remove the matching edge only; otherwise return the original string |
| `pad_left(width, fill = " ")` / `pad_right(width, fill = " ")` | Pad to a Unicode code-point width; fill must be non-empty |

`upper`, `lower`, and `capitalize` currently perform byte-oriented C locale case conversion; full Unicode case mapping is not promised.
