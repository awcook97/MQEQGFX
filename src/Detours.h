#pragma once

#include <mq/Plugin.h>

#ifndef DETOUR_TRAMPOLINE_DEF_MEMBER
#define DETOUR_TRAMPOLINE_DEF_MEMBER(cls, ret, name, argtypes)                  \
	ret name##_Placeholder argtypes;                                            \
	using name##_Type = decltype(&cls::name##_Placeholder);                     \
	inline static decltype(&cls::name##_Placeholder) name##_Ptr = nullptr;      \
	template <typename... Args>                                                 \
	ret name(Args&&... args) {                                                  \
		return (this->*name##_Ptr)(std::forward<Args>(args)...);                \
	}
#endif
