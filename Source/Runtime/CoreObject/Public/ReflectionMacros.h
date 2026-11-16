#pragma once

#define LIBECLASS(...)
#define LIBE_REFLECTION_JOIN_INNER(left, right) left##_##right
#define LIBE_REFLECTION_JOIN(left, right) LIBE_REFLECTION_JOIN_INNER(left, right)
#define LIBEGBODY() LIBE_REFLECTION_JOIN(LIBE_REFLECTION_FILE_ID, __LINE__)
#define LIBEPROPERTY(...)
#define LIBEFUNCTION(...)
