// A Lua lexer just thorough enough for a static scan of a script's source:
// it skips comments and strings (short and long-bracket), reads names,
// numbers and symbols, and resolves a short string's escapes into a
// bounded buffer. It never allocates and never runs the script. Internal
// to the scripting module.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "engine/math/script_behaviours.h"

namespace engine::scripting::detail {

enum class TokenKind : std::uint8_t {
  End,
  Name,
  Number,
  String,
  Symbol,
  /// Text the lexer cannot read (an unterminated string or comment).
  Error,
};

struct Token final {
  TokenKind kind = TokenKind::End;
  const char *begin = nullptr;
  std::size_t length = 0U;
  std::uint32_t line = 1U;
  /// For a String token, its value with escapes resolved; empty when it
  /// does not fit or holds an escape the scan does not read.
  char text[math::ScriptPropertyValue::kMaxTextLength + 1U] = {};
  bool textFits = true;
  bool textReadable = true;
};

class Lexer final {
public:
  Lexer(const char *source, std::size_t length) noexcept
      : m_source(source), m_end(source + length) {}

  Token next() noexcept {
    skip_space_and_comments();
    Token token{};
    token.line = m_line;
    token.begin = m_cursor;
    if (m_error) {
      token.kind = TokenKind::Error;
      return token;
    }
    if (m_cursor >= m_end) {
      return token;
    }
    const char c = *m_cursor;
    if (is_name_start(c)) {
      while ((m_cursor < m_end) && is_name_char(*m_cursor)) {
        ++m_cursor;
      }
      token.kind = TokenKind::Name;
    } else if (is_digit(c) || ((c == '.') && (m_cursor + 1 < m_end) &&
                               is_digit(m_cursor[1]))) {
      read_number();
      token.kind = TokenKind::Number;
    } else if ((c == '"') || (c == '\'')) {
      token.kind =
          read_quoted_string(&token) ? TokenKind::String : TokenKind::Error;
    } else if ((c == '[') && (long_bracket_level(m_cursor) >= 0)) {
      token.kind =
          read_long_string(&token) ? TokenKind::String : TokenKind::Error;
    } else {
      read_symbol();
      token.kind = TokenKind::Symbol;
    }
    token.length = static_cast<std::size_t>(m_cursor - token.begin);
    return token;
  }

private:
  static bool is_digit(char c) noexcept { return (c >= '0') && (c <= '9'); }
  static bool is_name_start(char c) noexcept {
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) ||
           (c == '_');
  }
  static bool is_name_char(char c) noexcept {
    return is_name_start(c) || is_digit(c);
  }

  /// The level of a long bracket opening at `at` ("[[" is 0, "[=[" 1), or
  /// -1 when `at` does not open one.
  int long_bracket_level(const char *at) const noexcept {
    if ((at >= m_end) || (*at != '[')) {
      return -1;
    }
    const char *p = at + 1;
    int level = 0;
    while ((p < m_end) && (*p == '=')) {
      ++level;
      ++p;
    }
    return ((p < m_end) && (*p == '[')) ? level : -1;
  }

  /// Advances past a long bracket body of `level` opened at m_cursor,
  /// copying it into `token` when one is given. False when unterminated.
  bool skip_long_bracket(int level, Token *token) noexcept {
    m_cursor += level + 2;
    // A newline right after the opening bracket is not part of the text.
    if ((m_cursor < m_end) && (*m_cursor == '\r')) {
      ++m_cursor;
    }
    if ((m_cursor < m_end) && (*m_cursor == '\n')) {
      ++m_line;
      ++m_cursor;
    }
    std::size_t written = 0U;
    while (m_cursor < m_end) {
      if (*m_cursor == ']') {
        const char *p = m_cursor + 1;
        int closing = 0;
        while ((p < m_end) && (*p == '=')) {
          ++closing;
          ++p;
        }
        if ((closing == level) && (p < m_end) && (*p == ']')) {
          m_cursor = p + 1;
          return true;
        }
      }
      if (*m_cursor == '\n') {
        ++m_line;
      }
      if (token != nullptr) {
        append(token, &written, *m_cursor);
      }
      ++m_cursor;
    }
    return false;
  }

  void skip_space_and_comments() noexcept {
    while (m_cursor < m_end) {
      const char c = *m_cursor;
      if (c == '\n') {
        ++m_line;
        ++m_cursor;
      } else if ((c == ' ') || (c == '\t') || (c == '\r') || (c == '\f') ||
                 (c == '\v')) {
        ++m_cursor;
      } else if ((c == '-') && (m_cursor + 1 < m_end) && (m_cursor[1] == '-')) {
        if (!skip_comment()) {
          return;
        }
      } else if ((c == '#') && (m_cursor == m_source) &&
                 (m_cursor + 1 < m_end) && (m_cursor[1] == '!')) {
        // A shebang line, which Lua skips too.
        skip_to_line_end();
      } else {
        return;
      }
    }
  }

  /// Skips a `--` comment at the cursor, long or to the line's end; false,
  /// with the lexer in error at the comment's line, when a long comment
  /// does not close.
  bool skip_comment() noexcept {
    const std::uint32_t commentLine = m_line;
    m_cursor += 2;
    const int level = long_bracket_level(m_cursor);
    if (level < 0) {
      skip_to_line_end();
      return true;
    }
    if (!skip_long_bracket(level, nullptr)) {
      m_error = true;
      m_line = commentLine;
      return false;
    }
    return true;
  }

  void skip_to_line_end() noexcept {
    while ((m_cursor < m_end) && (*m_cursor != '\n')) {
      ++m_cursor;
    }
  }

  void read_number() noexcept {
    const bool hex = (m_cursor + 1 < m_end) && (m_cursor[0] == '0') &&
                     ((m_cursor[1] == 'x') || (m_cursor[1] == 'X'));
    if (hex) {
      m_cursor += 2;
    }
    while (m_cursor < m_end) {
      const char c = *m_cursor;
      const bool exponent =
          hex ? ((c == 'p') || (c == 'P')) : ((c == 'e') || (c == 'E'));
      if (exponent && (m_cursor + 1 < m_end) &&
          ((m_cursor[1] == '+') || (m_cursor[1] == '-'))) {
        m_cursor += 2;
      } else if (is_name_char(c) || (c == '.')) {
        ++m_cursor;
      } else {
        return;
      }
    }
  }

  static void append(Token *token, std::size_t *written, char c) noexcept {
    if (*written + 1U >= sizeof(token->text)) {
      token->textFits = false;
      return;
    }
    token->text[(*written)++] = c;
    token->text[*written] = '\0';
  }

  bool read_quoted_string(Token *token) noexcept {
    const char quote = *m_cursor++;
    std::size_t written = 0U;
    while (m_cursor < m_end) {
      char c = *m_cursor++;
      if (c == quote) {
        return true;
      }
      if (c == '\n') {
        return false;
      }
      if (c == '\\') {
        if (m_cursor >= m_end) {
          return false;
        }
        const char escaped = *m_cursor++;
        switch (escaped) {
        case 'n':
          c = '\n';
          break;
        case 't':
          c = '\t';
          break;
        case 'r':
          c = '\r';
          break;
        case '\\':
        case '"':
        case '\'':
          c = escaped;
          break;
        case '\n':
          ++m_line;
          c = '\n';
          break;
        default:
          // \a \b \f \v \z \x \u{} and decimal escapes: skipped over,
          // and the value is reported as unreadable.
          token->textReadable = false;
          continue;
        }
      }
      append(token, &written, c);
    }
    return false;
  }

  bool read_long_string(Token *token) noexcept {
    return skip_long_bracket(long_bracket_level(m_cursor), token);
  }

  void read_symbol() noexcept {
    static constexpr const char *kLongSymbols[] = {
        "...", "..", "==", "~=", "<=", ">=", "//", "::", "<<", ">>"};
    for (const char *symbol : kLongSymbols) {
      const std::size_t length = std::strlen(symbol);
      if ((static_cast<std::size_t>(m_end - m_cursor) >= length) &&
          (std::memcmp(m_cursor, symbol, length) == 0)) {
        m_cursor += length;
        return;
      }
    }
    ++m_cursor;
  }

  const char *m_source;
  const char *m_end;
  const char *m_cursor = m_source;
  std::uint32_t m_line = 1U;
  bool m_error = false;
};

inline bool token_is(const Token &token, TokenKind kind,
                     const char *text) noexcept {
  return (token.kind == kind) && (std::strlen(text) == token.length) &&
         (std::memcmp(token.begin, text, token.length) == 0);
}

inline bool is_symbol(const Token &token, const char *text) noexcept {
  return token_is(token, TokenKind::Symbol, text);
}

inline bool is_name(const Token &token, const char *text) noexcept {
  return token_is(token, TokenKind::Name, text);
}

/// Copies a token's spelling into `out`; false when it does not fit.
inline bool copy_spelling(const Token &token, char *out,
                          std::size_t capacity) noexcept {
  if (token.length + 1U > capacity) {
    return false;
  }
  std::memcpy(out, token.begin, token.length);
  out[token.length] = '\0';
  return true;
}

} // namespace engine::scripting::detail
