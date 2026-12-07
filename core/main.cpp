#include "clang_client.hpp"
#include <algorithm>
#include <boost/crc.hpp>
#include <charconv>
#include <iostream>
#include <set>

std::string text(const js::object &object, std::string_view key)
{
	return std::string(object.at(key).as_string());
}
uint32_t checksum(const fs::path &path)
{
	auto bytes = readFile(path);
	boost::crc_32_type crc;
	crc.process_bytes(bytes.data(), bytes.size());
	return crc.checksum();
}
void validateInputs(const fs::path &db, const fs::path &project, const js::object &index)
{
	if (index.at("version") != 1 || !fs::equivalent(project, text(index, "project")))
		throw std::runtime_error("index project/version mismatch");
	const auto stamp = js::parse(readFile(db / "inputs.json")).as_object();
	if (!stamp.contains((db / "compile_commands.json").string()))
		throw std::runtime_error("stale compilation database: unexpected directory");
	if (!stamp.contains(project.string()))
		throw std::runtime_error("database project mismatch");
	for (auto &item : stamp)
	{
		fs::path file = fs::u8path(std::string(item.key()));
		if (!fs::exists(file) || item.value() != checksum(file))
			throw std::runtime_error("stale compilation database: " + file.string());
	}
	auto manifest = index.at("manifest").as_object();
	const auto content = project.parent_path() / "Content";
	for (const auto &entry : fs::recursive_directory_iterator(content))
	{
		if (entry.path().extension() != ".uasset")
			continue;
		auto name = entry.path().lexically_relative(content).generic_u8string();
		auto it = manifest.find(name);
		if (it == manifest.end() || it->value() != checksum(entry.path()))
			throw std::runtime_error("stale blueprint index: " + name);
		manifest.erase(it);
	}
	if (!manifest.empty())
		throw std::runtime_error("stale blueprint index: asset removed");
}
js::object position(const fs::path &file, int line, int column)
{
	if (line < 1 || column < 1)
		throw std::runtime_error("cursor positions start at one");
	return {{"textDocument", js::object{{"uri", fileUri(file)}}},
			{"position", js::object{{"line", line - 1}, {"character", column - 1}}}};
}
js::object findOwner(const js::object &index, const js::object &symbol)
{
	auto container = text(symbol, "containerName");
	if (container.size() >= 2 && container.substr(container.size() - 2) == "::")
		container.resize(container.size() - 2);
	const auto member = text(symbol, "name");
	auto declaration = symbol.at("declarationRange").as_object();
	for (const auto &item : index.at("owners").as_array())
	{
		const auto &owner = item.as_object();
		if (text(owner, "cpp") != container)
			continue;
		const auto &members = owner.at("members").as_array();
		if (std::find(members.begin(), members.end(), js::value(member)) == members.end())
			continue;
		const auto header = fs::u8path(text(owner, "header"));
		if (fs::exists(header) && text(declaration, "uri") == fileUri(header))
			return owner;
	}
	throw std::runtime_error("no reflected member matching the C++ owner, name and declaration header");
}
int coordinate(std::string_view input)
{
	int value = 0;
	auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value);
	if (error != std::errc{} || end != input.end() || value < 1)
		throw std::runtime_error("expected positive integer coordinate");
	return value;
}

// Resolve the reflected name back through the header. A same-class overload
// cannot be distinguished using UFunction name alone, so leave it unsupported.
js::object reflectedLocation(ClangClient &clang, const js::object &owner, const js::value &name)
{
	auto header = fs::u8path(text(owner, "header"));
	clang.open(header);
	auto document = js::object{{"uri", fileUri(header)}};
	auto outline = clang.request("textDocument/documentSymbol", {{"textDocument", document}}).as_array();
	js::array matches;
	for (const auto &entry : outline)
	{
		const auto &type = entry.as_object();
		if (type.at("name") != owner.at("cpp") || !type.contains("children"))
			continue;
		for (const auto &child : type.at("children").as_array())
		{
			const auto &member = child.as_object();
			if (member.at("name") == name)
				matches.push_back(member.at("selectionRange"));
		}
	}
	if (matches.size() != 1)
		throw std::runtime_error("unresolved or overloaded reflected member");
	return {{"uri", fileUri(header)}, {"range", matches.front()}};
}

js::object declarationForNode(ClangClient &clang, const js::object &index, const js::object &call)
{
	for (const auto &item : index.at("owners").as_array())
	{
		const auto &owner = item.as_object();
		if (owner.at("owner") == call.at("owner"))
			return reflectedLocation(clang, owner, call.at("member"));
	}
	throw std::runtime_error("no C++ declaration for blueprint node");
}

int main(int argc, char **argv)
{
	try
	{
		if (argc != 9 || (std::string_view(argv[1]) != "refs" && std::string_view(argv[1]) != "declaration"))
			throw std::runtime_error(
				"usage: openrider refs PROJECT DB_DIR INDEX CLANGD FILE LINE COLUMN (one-based UTF-16)\n"
				"       openrider declaration PROJECT DB_DIR INDEX CLANGD ASSET GRAPH NODE");
		const auto project = fs::canonical(argv[2]);
		const auto db = fs::canonical(argv[3]);
		auto index = js::parse(readFile(argv[4])).as_object();
		validateInputs(db, project, index);
		ClangClient clang(fs::canonical(argv[5]), db, project.parent_path());
		if (std::string_view(argv[1]) == "declaration")
		{
			for (const auto &entry : index.at("calls").as_array())
			{
				const auto &call = entry.as_object();
				if (call.at("asset") == argv[6] && call.at("graph") == argv[7] && call.at("node") == argv[8])
				{
					auto location = declarationForNode(clang, index, call);
					clang.finish();
					std::cout << js::serialize(location) << '\n';
					return 0;
				}
			}
			throw std::runtime_error("unknown blueprint node");
		}
		const auto file = fs::canonical(argv[6]);
		std::set<fs::path> units;
		const auto rows = js::parse(readFile(db / "compile_commands.json")).as_array();
		for (const auto &row : rows)
		{
			auto path = fs::canonical(fs::u8path(text(row.as_object(), "directory")) /
									  fs::u8path(text(row.as_object(), "file")));
			units.insert(path);
		}
		for (const auto &entry : fs::recursive_directory_iterator(project.parent_path() / "Source"))
		{
			if (entry.path().extension() == ".cpp" && !units.count(fs::canonical(entry.path())))
				throw std::runtime_error("stale compilation database: missing source " + entry.path().string());
		}
		for (const auto &unit : units)
			clang.open(unit);
		clang.open(file);
		const auto query = position(file, coordinate(argv[7]), coordinate(argv[8]));
		auto symbols = clang.request("textDocument/symbolInfo", query).as_array();
		if (symbols.size() != 1)
			throw std::runtime_error("cursor must resolve to one C++ symbol");
		auto symbol = symbols.front().as_object();
		auto owner = findOwner(index, symbol);
		auto declaration = reflectedLocation(clang, owner, symbol.at("name"));
		if (declaration != symbol.at("declarationRange"))
			throw std::runtime_error("source declaration differs from reflected member");
		js::array calls;
		for (const auto &item : index.at("calls").as_array())
		{
			const auto &call = item.as_object();
			if (call.at("owner") == owner.at("owner") && call.at("member") == symbol.at("name"))
				calls.push_back(call);
		}
		auto params = query;
		params["context"] = js::object{{"includeDeclaration", false}};
		auto refs = clang.request("textDocument/references", std::move(params));
		clang.finish();
		std::cout << js::serialize(js::object{{"symbol", symbol},
											  {"owner", owner.at("owner")},
											  {"cppReferences", refs},
											  {"blueprintCalls", calls}})
				  << '\n';
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "openrider: " << error.what() << '\n';
		return 1;
	}
}
