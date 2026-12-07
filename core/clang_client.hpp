#pragma once
#include <boost/json.hpp>
#include <filesystem>
#include <memory>
#include <string>

namespace js = boost::json;
namespace fs = std::filesystem;
std::string readFile(const fs::path& path);
std::string fileUri(const fs::path& path);
class ClangClient
{
public:
	ClangClient(const fs::path& executable, const fs::path& database, const fs::path& root);
	~ClangClient();
	void finish();
	void open(const fs::path& path);
	js::value request(std::string_view method, js::object params);
private:
	struct Process;
	std::unique_ptr<Process> process;
	void send(js::object message);
	unsigned sequence = 0;
};
