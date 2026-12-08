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
	clang.checkDiagnostics();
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

void openUnits(ClangClient &clang, const fs::path &db, const fs::path &project)
{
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
}

js::object references(ClangClient &clang, const js::object &index, const fs::path &file, int line, int column)
{
	clang.open(file);
	const auto query = position(file, line, column);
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
	clang.checkDiagnostics();
	return {
		{"symbol", symbol}, {"owner", owner.at("owner")}, {"cppReferences", refs}, {"blueprintCalls", calls}};
}

js::value declaration(ClangClient &clang, const js::object &index, const js::object &key)
{
	for (const auto &entry : index.at("calls").as_array())
	{
		const auto &call = entry.as_object();
		if (call.at("asset") == key.at("asset") && call.at("graph") == key.at("graph") &&
			call.at("node") == key.at("node"))
			return declarationForNode(clang, index, call);
	}
	throw std::runtime_error("unknown blueprint node");
}

void reply(const js::object &message) { std::cout << js::serialize(message) << std::endl; }

void serve(ClangClient &clang, const fs::path &project, const fs::path &db, const fs::path &indexPath,
		   js::object &index)
{
	reply({{"event", "ready"}, {"clangdPid", clang.pid()}});
	std::string line;
	while (std::getline(std::cin, line))
	{
		js::value id;
		try
		{
			const auto message = js::parse(line).as_object();
			id = message.at("id");
			const auto method = text(message, "method");
			if (method == "close")
			{
				reply({{"id", id}, {"result", true}});
				return;
			}
			js::value result;
			if (method == "status")
				result = js::object{{"clangdPid", clang.pid()}};
			else if (method == "reloadIndex")
			{
				auto next = js::parse(readFile(indexPath)).as_object();
				validateInputs(db, project, next);
				index = std::move(next);
				result = true;
			}
			else if (method == "declaration")
			{
				validateInputs(db, project, index);
				result = declaration(clang, index, message);
			}
			else if (method == "change" || method == "refs" || method == "completion" || method == "definition")
			{
				const auto file = fs::canonical(project.parent_path() / fs::u8path(text(message, "file")));
				clang.open(file);
				if (method == "change")
				{
					clang.change(file, message.at("version").to_number<int>(), text(message, "text"));
					result = true;
				}
				else
				{
					const auto row = message.at("line").to_number<int>();
					const auto column = message.at("column").to_number<int>();
					if (method == "refs")
					{
						validateInputs(db, project, index);
						result = references(clang, index, file, row, column);
					}
					else
						result = clang.request("textDocument/" + method, position(file, row, column));
				}
			}
			else
				throw std::runtime_error("unknown session method: " + method);
			reply({{"id", id}, {"result", std::move(result)}});
		}
		catch (const std::exception &error)
		{
			reply({{"id", id}, {"error", error.what()}});
		}
	}
}

int main(int argc, char **argv)
{
	try
	{
		const std::string mode = argc > 1 ? argv[1] : "";
		if (!((argc == 6 && mode == "session") || (argc == 9 && (mode == "refs" || mode == "declaration"))))
			throw std::runtime_error(
				"usage: openrider session PROJECT DB_DIR INDEX CLANGD\n"
				"       openrider refs PROJECT DB_DIR INDEX CLANGD FILE LINE COLUMN\n"
				"       openrider declaration PROJECT DB_DIR INDEX CLANGD ASSET GRAPH NODE");
		const auto project = fs::canonical(argv[2]);
		const auto db = fs::canonical(argv[3]);
		auto index = js::parse(readFile(argv[4])).as_object();
		validateInputs(db, project, index);
		ClangClient clang(fs::canonical(argv[5]), db, project.parent_path());
		if (mode != "declaration")
			openUnits(clang, db, project);
		if (mode == "session")
			serve(clang, project, db, argv[4], index);
		else
		{
			const auto result =
				mode == "refs"
					? js::value(references(clang, index, fs::canonical(argv[6]), coordinate(argv[7]),
										   coordinate(argv[8])))
					: declaration(clang, index, {{"asset", argv[6]}, {"graph", argv[7]}, {"node", argv[8]}});
			std::cout << js::serialize(result) << '\n';
		}
		clang.finish();
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "openrider: " << error.what() << '\n';
		return 1;
	}
}
