# `test` module

The `test` module is a pure-Lucy helper library for writing small assertion-based
regression suites. Import it explicitly with `import test`.

## Assertions

| Function | Parameters | Return / behavior |
|---|---|---|
| `test.equal(actual, expected, message = "")` | Values to compare; optional message | Returns nil on equality; throws `AssertionError` otherwise. |
| `test.not_equal(actual, unexpected, message = "")` | Values to compare; optional message | Returns nil when values differ; throws otherwise. |
| `test.truthy(value, message = "")` | Value and optional message | Throws unless the value is truthy. |
| `test.falsy(value, message = "")` | Value and optional message | Throws unless the value is falsy. |
| `test.close(actual, expected, tolerance = 0.000001, message = "")` | Numeric values and tolerance | Throws when absolute difference exceeds tolerance. |
| `test.includes(collection, item, message = "")` | Collection and expected member | Throws unless `include?` succeeds. |
| `test.raises(callback, error_name = "Exception")` | Callable and optional error-name prefix | Throws unless callback raises the requested error. |

## Test execution and counters

- `test.run(name, callback)` runs one callback, reports success/failure, and returns a Boolean.
- `test.passed()` returns the passed-test count.
- `test.failed()` returns the failed-test count.
- `test.summary()` prints `<passed> passed, <failed> failed` and returns whether no failures occurred.
- `test.finish()` prints the summary and exits with status 1 when failures exist.

## Example

```lucy
import test

func adds_numbers() {
    test.equal(1 + 1, 2)
}

test.run("addition", adds_numbers)
test.finish()
```

The module catches exceptions inside `test.run` so subsequent tests continue.
