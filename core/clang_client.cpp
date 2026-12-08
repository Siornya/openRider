#include "clang_client.hpp"
#include <boost/process/v1/args.hpp>
#include <boost/process/v1/child.hpp>
#include <boost/process/v1/io.hpp>
#include <fstream>
#include <sstream>

namespace bp = boost::process::v1;
std::string readFile(const fs::path& path) {
	std::ifstream stream(path, std::ios::binary);
	if (!stream) throw std::runtime_error("cannot read: " + path.string());
	return {std::istreambuf_iterator<char>(stream), {}};
}
std::string fileUri(const fs::path& path) {
	const auto name = fs::canonical(path).generic_u8string();
	std::string uri = name.front() == '/' ? "file://" : "file:///";
	constexpr char hex[] = "0123456789ABCDEF";
	for (unsigned char c : name) {
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		    std::string_view("-._~/:").find(c) != std::string_view::npos)
			uri += static_cast<char>(c);
		else {
			uri += '%';
			uri += hex[c >> 4];
			uri += hex[c & 15];
		}
	}
	return uri;
}

struct ClangClient::Process {
	bp::opstream input;
	bp::ipstream output;
	bp::child child;
	Process(const fs::path& executable, const fs::path& db)
	    : child(executable.string(),
	            bp::args(std::vector<std::string>{"--compile-commands-dir=" + db.string(), "--sync",
	                                              "--background-index=0", "--enable-config=0", "--log=error"}),
	            bp::std_in<input, bp::std_out> output) {}
};

ClangClient::ClangClient(const fs::path& executable, const fs::path& database, const fs::path& root)
    : process(std::make_unique<Process>(executable, database)) {
	request("initialize",
	        {{"processId", nullptr},
	         {"rootUri", fileUri(root)},
	         {"capabilities",
	          js::object{{"textDocument",
	                      js::object{{"documentSymbol", js::object{{"hierarchicalDocumentSymbolSupport", true}}}}}}}});
	send({{"method", "initialized"}, {"params", js::object{}}});
}
unsigned long ClangClient::pid() const {
	return process->child.id();
}
void ClangClient::finish() {
	request("shutdown", {});
	send({{"method", "exit"}});
	process->child.wait();
}
ClangClient::~ClangClient() = default;
void ClangClient::send(js::object message) {
	message["jsonrpc"] = "2.0";
	const auto data = js::serialize(message);
	process->input << "Content-Length: " << data.size() << "\r\n\r\n" << data << std::flush;
	if (!process->input) throw std::runtime_error("clangd input closed");
}
js::value ClangClient::request(std::string_view method, js::object params) {
	const auto id = ++sequence;
	send({{"id", id}, {"method", method}, {"params", std::move(params)}});
	for (;;) {
		std::string line;
		std::size_t length = 0;
		auto& stream = process->output;
		while (std::getline(stream, line) && line != "\r" && !line.empty()) {
			if (line.rfind("Content-Length:", 0) == 0) length = std::stoul(line.substr(15));
		}
		if (!stream || length == 0 || length > 64 * 1024 * 1024) throw std::runtime_error("invalid clangd response");
		std::string body(length, '\0');
		if (!stream.read(body.data(), length)) throw std::runtime_error("clangd closed stdout");
		auto response = js::parse(body).as_object();
		if (auto* methodName = response.if_contains("method");
		    methodName && *methodName == "textDocument/publishDiagnostics") {
			const auto& report = response.at("params").as_object();
			const std::string uri(report.at("uri").as_string());
			diagnostics.erase(uri);
			for (const auto& value : report.at("diagnostics").as_array()) {
				const auto& diagnostic = value.as_object();
				if (const auto* severity = diagnostic.if_contains("severity"); severity && *severity == 1) {
					diagnostics[uri] = std::string(diagnostic.at("message").as_string());
					break;
				}
			}
		}
		if (response.contains("method") || !response.contains("id") || response.at("id") != id) continue;
		if (response.contains("error")) throw std::runtime_error(js::serialize(response.at("error")));
		return response.at("result");
	}
}
void ClangClient::checkDiagnostics() const {
	if (!diagnostics.empty())
		throw std::runtime_error("clangd parse error in " + diagnostics.begin()->first + ": " +
		                         diagnostics.begin()->second);
}
void ClangClient::open(const fs::path& path) {
	auto uri = fileUri(path);
	if (versions.count(uri)) return;
	send({{"method", "textDocument/didOpen"},
	      {"params",
	       js::object{{"textDocument",
	                   js::object{{"uri", uri}, {"version", 1}, {"languageId", "cpp"}, {"text", readFile(path)}}}}}});
	versions.emplace(uri, 1);
	// Wait until this translation unit is parsed before querying its dynamic index.
	request("textDocument/documentSymbol", {{"textDocument", js::object{{"uri", uri}}}});
}

void ClangClient::change(const fs::path& path, int version, std::string contents) {
	const auto uri = fileUri(path);
	auto& current = versions.at(uri);
	if (version <= current) throw std::runtime_error("document version must increase");
	send({{"method", "textDocument/didChange"},
	      {"params", js::object{{"textDocument", js::object{{"uri", uri}, {"version", version}}},
	                            {"contentChanges", js::array{js::object{{"text", std::move(contents)}}}}}}});
	current = version;
}
