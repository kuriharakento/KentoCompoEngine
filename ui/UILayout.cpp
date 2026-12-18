#include "ui/UILayout.h"

#include <fstream>
#include <system_error>

#include "base/Logger.h"
#include "base/PathManager.h"

namespace KCE
{
namespace
{
constexpr const char* kLayoutDirectory = "json/ui";
constexpr int kJsonIndent = 4;
}

std::filesystem::path GetUILayoutFilePath(const std::string& name)
{
	return PathManager::GetApplicationResourceRoot() / kLayoutDirectory / (name + ".json");
}

bool LoadUILayoutFile(const std::string& name, UIWidgetTree& tree)
{
	std::ifstream input(GetUILayoutFilePath(name));
	if (!input)
	{
		return false;
	}
	try
	{
		nlohmann::json json;
		input >> json;
		if (!tree.FromJson(json))
		{
			Logger::Log("UILayout: 形式が不正です: " + name + "\n", Logger::LogLevel::Error);
			return false;
		}
	}
	catch (const nlohmann::json::exception& e)
	{
		Logger::Log(std::string("UILayout: JSON を読めません: ") + e.what() + "\n", Logger::LogLevel::Error);
		return false;
	}
	return true;
}

bool SaveUILayoutFile(const std::string& name, const UIWidgetTree& tree)
{
	const std::filesystem::path fullPath = GetUILayoutFilePath(name);
	std::error_code error;
	std::filesystem::create_directories(fullPath.parent_path(), error);
	const std::filesystem::path tempPath = fullPath.string() + ".tmp";
	{
		std::ofstream output(tempPath);
		if (!output)
		{
			Logger::Log("UILayout: 保存先を開けません: " + tempPath.string() + "\n", Logger::LogLevel::Error);
			return false;
		}
		output << tree.ToJson().dump(kJsonIndent);
		if (!output)
		{
			Logger::Log("UILayout: 書き込みに失敗しました: " + tempPath.string() + "\n", Logger::LogLevel::Error);
			return false;
		}
	}
	std::filesystem::rename(tempPath, fullPath, error);
	if (error)
	{
		std::filesystem::remove(fullPath, error);
		std::filesystem::rename(tempPath, fullPath, error);
		if (error)
		{
			Logger::Log("UILayout: 保存の確定に失敗しました: " + error.message() + "\n", Logger::LogLevel::Error);
			return false;
		}
	}
	return true;
}

bool UILayout::Load(const std::string& name, const UIResources& resources)
{
	UIWidgetTree tree;
	if (!LoadUILayoutFile(name, tree))
	{
		return false;
	}
	BuildUICanvas(tree, resources, canvas_);
	return true;
}
} // namespace KCE
