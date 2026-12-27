package com.monoflac.mc.audio;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Minimal, zero-dependency RFC 8259 JSON parser used internally by
 * {@link LrcParser} and {@link FfmpegBridge}.
 */
final class MinimalJson {

    private static final int MAX_DEPTH = 64;

    private final String src;
    private final int len;
    private int pos;

    private MinimalJson(String src) {
        this.src = src;
        this.len = src.length();
        this.pos = 0;
    }

    static Object parse(String json) {
        if (json == null || json.isBlank()) {
            throw new IllegalArgumentException("Empty JSON input");
        }
        MinimalJson parser = new MinimalJson(json);
        parser.skipWhitespace();
        Object value = parser.parseValue(0);
        parser.skipWhitespace();
        if (parser.pos != parser.len) {
            throw new IllegalArgumentException("Trailing characters at index " + parser.pos);
        }
        return value;
    }

    @SuppressWarnings("unchecked")
    static Map<String, Object> asMap(Object value) {
        if (value instanceof Map<?, ?> map) {
            return (Map<String, Object>) map;
        }
        return null;
    }

    @SuppressWarnings("unchecked")
    static List<Object> asList(Object value) {
        if (value instanceof List<?> list) {
            return (List<Object>) list;
        }
        return null;
    }

    static String asString(Object value) {
        if (value instanceof String s) {
            return s;
        }
        return null;
    }

    static double asDouble(Object value, double defaultValue) {
        if (value instanceof Number n) {
            double d = n.doubleValue();
            return Double.isFinite(d) ? d : defaultValue;
        }
        if (value instanceof String s) {
            String trimmed = s.trim();
            if (!trimmed.isEmpty()) {
                try {
                    double d = Double.parseDouble(trimmed);
                    return Double.isFinite(d) ? d : defaultValue;
                } catch (NumberFormatException ignored) {
                    return defaultValue;
                }
            }
        }
        return defaultValue;
    }

    static long asLong(Object value, long defaultValue) {
        if (value instanceof Long l) {
            return l;
        }
        if (value instanceof Number n) {
            return n.longValue();
        }
        if (value instanceof String s) {
            String trimmed = s.trim();
            if (!trimmed.isEmpty()) {
                try {
                    return Long.parseLong(trimmed);
                } catch (NumberFormatException ignored) {
                    try {
                        double d = Double.parseDouble(trimmed);
                        return Double.isFinite(d) ? Math.round(d) : defaultValue;
                    } catch (NumberFormatException ignored2) {
                        return defaultValue;
                    }
                }
            }
        }
        return defaultValue;
    }

    static int asInt(Object value, int defaultValue) {
        long v = asLong(value, defaultValue);
        if (v < Integer.MIN_VALUE || v > Integer.MAX_VALUE) {
            return defaultValue;
        }
        return (int) v;
    }

    private Object parseValue(int depth) {
        if (depth > MAX_DEPTH) {
            throw new IllegalArgumentException("JSON nesting depth exceeded");
        }
        skipWhitespace();
        if (pos >= len) {
            throw new IllegalArgumentException("Unexpected end of JSON");
        }
        char c = src.charAt(pos);
        return switch (c) {
            case '{' -> parseObject(depth + 1);
            case '[' -> parseArray(depth + 1);
            case '"' -> parseString();
            case 't' -> parseLiteral("true", Boolean.TRUE);
            case 'f' -> parseLiteral("false", Boolean.FALSE);
            case 'n' -> parseLiteral("null", null);
            default -> {
                if (c == '-' || (c >= '0' && c <= '9')) {
                    yield parseNumber();
                }
                throw new IllegalArgumentException("Unexpected character '" + c + "' at index " + pos);
            }
        };
    }

    private Map<String, Object> parseObject(int depth) {
        pos++; // skip '{'
        Map<String, Object> map = new LinkedHashMap<>();
        skipWhitespace();
        if (pos < len && src.charAt(pos) == '}') {
            pos++;
            return map;
        }
        while (true) {
            skipWhitespace();
            if (pos >= len || src.charAt(pos) != '"') {
                throw new IllegalArgumentException("Expected string key at index " + pos);
            }
            String key = parseString();
            skipWhitespace();
            if (pos >= len || src.charAt(pos) != ':') {
                throw new IllegalArgumentException("Expected ':' at index " + pos);
            }
            pos++;
            Object val = parseValue(depth);
            map.put(key, val);
            skipWhitespace();
            if (pos >= len) {
                throw new IllegalArgumentException("Unterminated JSON object");
            }
            char next = src.charAt(pos++);
            if (next == '}') {
                return map;
            }
            if (next != ',') {
                throw new IllegalArgumentException("Expected ',' or '}' at index " + (pos - 1));
            }
        }
    }

    private List<Object> parseArray(int depth) {
        pos++; // skip '['
        List<Object> list = new ArrayList<>();
        skipWhitespace();
        if (pos < len && src.charAt(pos) == ']') {
            pos++;
            return list;
        }
        while (true) {
            list.add(parseValue(depth));
            skipWhitespace();
            if (pos >= len) {
                throw new IllegalArgumentException("Unterminated JSON array");
            }
            char next = src.charAt(pos++);
            if (next == ']') {
                return list;
            }
            if (next != ',') {
                throw new IllegalArgumentException("Expected ',' or ']' at index " + (pos - 1));
            }
        }
    }

    private String parseString() {
        pos++; // skip opening '"'
        StringBuilder sb = new StringBuilder();
        while (pos < len) {
            char c = src.charAt(pos++);
            if (c == '"') {
                return sb.toString();
            }
            if (c == '\\') {
                if (pos >= len) {
                    throw new IllegalArgumentException("Unterminated escape sequence");
                }
                char esc = src.charAt(pos++);
                switch (esc) {
                    case '"' -> sb.append('"');
                    case '\\' -> sb.append('\\');
                    case '/' -> sb.append('/');
                    case 'b' -> sb.append('\b');
                    case 'f' -> sb.append('\f');
                    case 'n' -> sb.append('\n');
                    case 'r' -> sb.append('\r');
                    case 't' -> sb.append('\t');
                    case 'u' -> {
                        if (pos + 4 > len) {
                            throw new IllegalArgumentException("Incomplete unicode escape");
                        }
                        int codeUnit = 0;
                        for (int k = 0; k < 4; k++) {
                            int digit = Character.digit(src.charAt(pos + k), 16);
                            if (digit < 0) {
                                throw new IllegalArgumentException("Invalid hex digit in unicode escape");
                            }
                            codeUnit = (codeUnit << 4) | digit;
                        }
                        pos += 4;
                        sb.append((char) codeUnit);
                    }
                    default -> throw new IllegalArgumentException("Invalid escape '\\" + esc + "'");
                }
            } else {
                sb.append(c);
            }
        }
        throw new IllegalArgumentException("Unterminated JSON string");
    }

    private Number parseNumber() {
        int start = pos;
        if (src.charAt(pos) == '-') {
            pos++;
        }
        if (pos >= len || !isDigit(src.charAt(pos))) {
            throw new IllegalArgumentException("Invalid number at index " + start);
        }
        if (src.charAt(pos) == '0') {
            pos++;
        } else {
            while (pos < len && isDigit(src.charAt(pos))) {
                pos++;
            }
        }
        boolean isFloat = false;
        if (pos < len && src.charAt(pos) == '.') {
            isFloat = true;
            pos++;
            if (pos >= len || !isDigit(src.charAt(pos))) {
                throw new IllegalArgumentException("Invalid fraction at index " + pos);
            }
            while (pos < len && isDigit(src.charAt(pos))) {
                pos++;
            }
        }
        if (pos < len && (src.charAt(pos) == 'e' || src.charAt(pos) == 'E')) {
            isFloat = true;
            pos++;
            if (pos < len && (src.charAt(pos) == '+' || src.charAt(pos) == '-')) {
                pos++;
            }
            if (pos >= len || !isDigit(src.charAt(pos))) {
                throw new IllegalArgumentException("Invalid exponent at index " + pos);
            }
            while (pos < len && isDigit(src.charAt(pos))) {
                pos++;
            }
        }
        String raw = src.substring(start, pos);
        if (!isFloat) {
            try {
                return Long.parseLong(raw);
            } catch (NumberFormatException ignored) {
                // Fall through to Double for very large integers.
            }
        }
        return Double.parseDouble(raw);
    }

    private Object parseLiteral(String literal, Object value) {
        if (src.startsWith(literal, pos)) {
            pos += literal.length();
            return value;
        }
        throw new IllegalArgumentException("Expected '" + literal + "' at index " + pos);
    }

    private void skipWhitespace() {
        while (pos < len) {
            char c = src.charAt(pos);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                pos++;
            } else {
                break;
            }
        }
    }

    private static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }
}
