#include "online_catalogue.h"
#include "common/community/sdk/transport.h"
#include "common/paths.h"
#include <QSaveFile>
#include <chrono>
#include <fstream>
#include <mutex>
#include <thread>

namespace cave::launcher {
namespace {
CatalogueStatus Refresh(const fs::path& root,bool manual) {
  try {
    const auto url=CatalogueUrl(root);
    if(url.empty())return CatalogueStatus::Disabled;
    const auto base=DataChild(root,"user-data");
    if(base!=root/"user-data")return CatalogueStatus::Failed;
    const auto cache=base/"providers-online.cache";
    if(DataChild(base,"providers-online.cache")!=cache || IsLinkedPath(cache))return CatalogueStatus::Failed;
    std::string previous;
    if(fs::is_regular_file(cache) && fs::file_size(cache)<=260*1024) {
      std::ifstream file(cache,std::ios::binary);
      std::string source;
      if(std::getline(file,source) && source==url) {
        previous.assign(std::istreambuf_iterator<char>(file),{});
        const auto age=fs::file_time_type::clock::now()-fs::last_write_time(cache);
        if(!manual && age>=std::chrono::hours(0) && age<std::chrono::hours(6))
          return CatalogueStatus::Current;
      }
    }
    auto data=evac::Request(url,256*1024).body;
    if(data.empty())return CatalogueStatus::Failed;
    ReadRegistry(root,Catalogue(),data);
    fs::create_directories(base);
    QSaveFile file(QString::fromStdString(Utf8(cache)));
    const auto text=url+"\n"+data;
    if(!file.open(QIODevice::WriteOnly) || file.write(text.data(),qint64(text.size()))!=qint64(text.size()) ||
        !file.commit())return CatalogueStatus::Failed;
    return previous==data?CatalogueStatus::Current:CatalogueStatus::Updated;
  }catch(const std::exception&){return CatalogueStatus::Failed;}
}
}
std::shared_future<CatalogueStatus> RefreshCatalogue(const fs::path& root,bool manual) {
  static std::mutex mutex;
  static std::shared_future<CatalogueStatus> pending;
  static fs::path current;
  std::lock_guard guard(mutex);
  if(root==current && pending.valid() && pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
    return pending;
  std::packaged_task<CatalogueStatus()> task([root,manual]{return Refresh(root,manual);});
  current=root;
  pending=task.get_future().share();
  std::thread(std::move(task)).detach();
  return pending;
}
}
