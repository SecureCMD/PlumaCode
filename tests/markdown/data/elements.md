# Block elements

- First level with **bold**
  - Second level
    - Third level with `code`
  - Back to second
- First again

1. Ordered one
2. Ordered two
   1. Nested ordered
   2. Nested *again*
10. Ten

- [ ] Task with a [link](https://example.com)
  - [x] Nested done task
- [ ] Last task

> A quote with a list:
> - quoted item
> - another one

```cpp
// Comment
int main(int argc, char** argv) {
    const char* s = "string";
    return 42;
}
```

```python
def greet(name: str) -> None:
    """Docstring."""
    print(f"Hello {name}")  # comment
```

```json
{"key": "value", "n": 3, "ok": true}
```

| Left | Center | Right |
|:-----|:------:|------:|
| **bold** | `code` | 1 |
| *italic* | [link](https://x.y) | 1000 |
| ~~gone~~ | plain | 3.14 |
