#pragma once
#include <boost/json.hpp>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace js = boost::json;
namespace fs = std::filesystem;
std::string readFile(const fs::path& path);
std::string fileUri(const fs::path& path);
class ClangClient {
  public:
	ClangClient(const fs::path& executable, const fs::path& database, const fs::path& root);
	~ClangClient();
	unsigned long pid() const;
	void finish();
	void checkDiagnostics() const;
	void open(const fs::path& path);
	void change(const fs::path& path, int version, std::string contents);
	js::value request(std::string_view method, js::object params);

  private:
	struct Process;
	std::unique_ptr<Process> process;
	void send(js::object message);
	std::map<std::string, int> versions;
	std::map<std::string, std::string> diagnostics;
	unsigned sequence = 0;
};
