#include <cstdio>
#include <process.h>
#include <string_view>

auto wmain(const int argc, const wchar_t* const argv[]) -> int
{
	bool manual = false;
	const wchar_t* scenario = nullptr;
	for (int i = 1; i < argc; ++i)
	{
		const std::wstring_view option{argv[i]};
		if (option == L"--no-browser" && !manual)
		{
			manual = true;
		}
		else if (option == L"--scenario" && !scenario && i + 1 < argc)
		{
			const std::wstring_view name{argv[++i]};
			if (name.empty() || name.starts_with(L"-") || name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789-") != std::wstring_view::npos)
			{
				std::fputs("Invalid scenario name\n", stderr);
				return 1;
			}

			scenario = argv[i];
		}
		else
		{
			std::fputs("Usage: cg-web [--no-browser] [--scenario default|special|synchro|formula|infinity|link|ip|wonder]\n", stderr);
			return option == L"--help" ? 0 : 1;
		}
	}

	const auto result = _wspawnl(
		_P_WAIT,
		L"" CG_NODE_EXECUTABLE,
		L"\"" CG_NODE_EXECUTABLE L"\"",
		L"\"" CG_WEB_SCRIPT L"\"",
		L"\"" CG_SERVER_EXECUTABLE L"\"",
		L"--client-host",
		L"\"" CG_CLIENT_HOST_EXECUTABLE L"\"",
		L"--launcher",
		L"--scenario",
		scenario ? scenario : L"default",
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
