#include "../core/clang_client.hpp"
#include <algorithm>
#include <iostream>

int main(int argc, char **argv)
{
	try
	{
		if (argc != 4)
			throw std::runtime_error("usage: check_clangd CLANGD DB_DIR PROJECT");
		const auto root = fs::canonical(argv[3]).parent_path();
		auto cpp = root / "Source/Probe/ProbeActors.cpp";
		auto header = root / "Source/Probe/ProbeActors.h";
		ClangClient client(fs::canonical(argv[1]), fs::canonical(argv[2]), root);
		client.open(cpp);
		auto members =
			client
				.request("textDocument/completion", {{"textDocument", js::object{{"uri", fileUri(cpp)}}},
													 {"position", js::object{{"line", 7}, {"character", 8}}}})
				.as_object()
				.at("items")
				.as_array();
		bool found = std::any_of(
			members.begin(), members.end(), [](const auto &v)
			{ return v.as_object().at("label").as_string().find("ApplyEffect") != js::string::npos; });
		if (!found)
			throw std::runtime_error("missing ApplyEffect in target member completions");
		std::cout << "PASS UE member completion\n";
		client.open(header);
		auto doc = js::object{{"uri", fileUri(header)}};
		auto original = readFile(header);
		auto outline = [&]()
		{ return js::serialize(client.request("textDocument/documentSymbol", {{"textDocument", doc}})); };
		const std::string sentinel = "FOpenRiderChangedHeader";
		if (outline().find(sentinel) != std::string::npos)
			throw std::runtime_error("unexpected initial symbol");
		client.change(header, 2, original + "\nstruct " + sentinel + " {};\n");
		if (outline().find(sentinel) == std::string::npos)
			throw std::runtime_error("new header symbol is missing");
		client.change(header, 3, original);
		if (outline().find(sentinel) != std::string::npos)
			throw std::runtime_error("stale header symbol");
		client.finish();
		std::cout << "PASS header document symbols update after add/remove in one clangd session\n";
		return 0;
	}
	catch (const std::exception &e)
	{
		std::cerr << e.what() << '\n';
		return 1;
	}
}
