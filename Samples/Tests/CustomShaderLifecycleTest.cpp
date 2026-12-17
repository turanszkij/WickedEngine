#include "WickedEngine.h"

#include <iostream>
#include <string>

namespace
{
	bool Check(bool condition, const char* message)
	{
		if (!condition)
		{
			std::cerr << "CustomShader lifecycle test failed: " << message << '\n';
		}
		return condition;
	}
}

int main()
{
	using namespace wi::renderer;

	const size_t initialCount = GetCustomShaders().size();
	CustomShader first;
	first.name = "first";
	first.filterMask = wi::enums::FILTER_OPAQUE;
	const int firstID = RegisterCustomShader(first);
	if (!Check(firstID >= 0, "registration returned an invalid ID"))
		return 1;

	CustomShader resolved;
	if (!Check(!GetCustomShader(-1, resolved), "negative ID resolved") ||
		!Check(!GetCustomShader(firstID + 1, resolved), "unregistered ID resolved"))
		return 1;
	if (!Check(GetCustomShader(firstID, resolved), "registered shader could not be resolved") ||
		!Check(resolved.id == firstID, "resolved shader ID changed") ||
		!Check(resolved.name == first.name, "resolved shader payload differs"))
		return 1;

	CustomShader replacement = first;
	replacement.name = "replacement";
	replacement.filterMask = wi::enums::FILTER_TRANSPARENT;
	replacement.pso[wi::enums::RENDERPASS_MAIN].desc.pt = wi::graphics::PrimitiveTopology::LINELIST;
	const size_t countBeforeUpdate = GetCustomShaders().size();
	if (!Check(UpdateCustomShader(firstID, replacement), "valid update failed") ||
		!Check(GetCustomShaders().size() == countBeforeUpdate, "update grew active registry storage") ||
		!Check(GetCustomShader(firstID, resolved), "updated shader could not be resolved") ||
		!Check(resolved.id == firstID, "update changed stable ID") ||
		!Check(resolved.name == replacement.name, "update did not publish replacement") ||
		!Check(resolved.filterMask == replacement.filterMask, "update did not replace filter mask") ||
		!Check(resolved.pso[wi::enums::RENDERPASS_MAIN].desc.pt == wi::graphics::PrimitiveTopology::LINELIST, "update did not replace PSO payload"))
		return 1;

	CustomShader retainedCopy = resolved;
	CustomShader invalidReplacement;
	invalidReplacement.name = "invalid";
	if (!Check(!UpdateCustomShader(-1, invalidReplacement), "invalid update succeeded") ||
		!Check(GetCustomShader(firstID, resolved), "invalid update removed valid shader") ||
		!Check(resolved.name == replacement.name, "invalid update modified valid shader"))
		return 1;

	CustomShader second;
	second.name = "second";
	const int secondID = RegisterCustomShader(second);
	if (!Check(secondID >= 0 && secondID != firstID, "registration did not return a unique ID") ||
		!Check(UnregisterCustomShader(firstID), "valid unregister failed") ||
		!Check(!GetCustomShader(firstID, resolved), "stale ID resolved after unregister") ||
		!Check(!UnregisterCustomShader(firstID), "repeated unregister succeeded") ||
		!Check(GetCustomShader(secondID, resolved), "swap-removal invalidated another shader") ||
		!Check(retainedCopy.name == replacement.name, "published copy did not survive retirement"))
		return 1;

	int activeID = RegisterCustomShader(first);
	if (!Check(activeID >= 0 && activeID != firstID && activeID != secondID, "unregistered ID was reused"))
		return 1;

	if (!Check(UnregisterCustomShader(activeID), "final shader unregister failed") ||
		!Check(UnregisterCustomShader(secondID), "second shader unregister failed") ||
		!Check(GetCustomShaders().size() == initialCount, "registry did not return to initial size"))
		return 1;

	std::cout << "CustomShader lifecycle test passed\n";
	return 0;
}
