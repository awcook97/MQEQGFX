#pragma once

#include <mq/Plugin.h>

#include <string>
#include <vector>

namespace eqgfx::unitframes {

struct MissingLine
{
	std::string label;
	int         icon = -1;
	bool        debuff = false;
};

void MissingFor(PlayerClient* sp, const std::vector<int>& spellIds, std::vector<MissingLine>& out);
uint32_t GroupClassMask();
void BuffTypesChat(const char* line);

} // namespace eqgfx::unitframes
