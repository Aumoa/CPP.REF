#pragma once

// Include String_.h before using TEXT. This header keeps the forced include light.
#define LIBE_TEXT_LITERAL(value) u##value

#undef TEXT
#define TEXT(value) ::libe::String(LIBE_TEXT_LITERAL(value), sizeof(LIBE_TEXT_LITERAL(value)) / sizeof(char16_t) - 1)
