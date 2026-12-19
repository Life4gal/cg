#include <cstdio>
#include <process.h>
#include <string_view>

auto wmain(const int argc, const wchar_t* const argv[]) -> int
{
	const auto manual = argc == 2 && std::wstring_view{argv[1]} == L"--no-browser";
	if (argc > 1 && !manual)
	{
		std::fputs("Usage: cg-web-new [--no-browser]\n", stderr);
		return 1;
	}

	const auto result = _wspawnl(
		_P_WAIT,
		L"" CG_NODE_EXECUTABLE,
		L"\"" CG_NODE_EXECUTABLE L"\"",
		L"\"" CG_WEB_SCRIPT L"\"",
		L"\"" CG_SERVER_EXECUTABLE L"\"",
		L"--launcher",
		manual ? L"--no-browser" : nullptr,
		nullptr
	);

	if (result == -1)
	{
		std::perror("Failed to start Node.js");
		return 1;
	}

	return static_cast<int>(result);
}
