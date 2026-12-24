#include "Recovery.h"

#include <engine/core/Files.h>

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_thread.h>

#include <chrono>
#include <ctime>
#include <fstream>
#include <random>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace cave {

namespace fs = std::filesystem;

namespace {

// Paths are kept as UTF-8 in a copy, whatever the code page of this computer.
std::string Utf8(const std::string& path)
{
  const std::u8string text = fs::path(path).u8string();
  return {text.begin(), text.end()};
}

std::string FromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())).string(); }

// A session holds a lock that the system drops however the session ends.
#ifdef _WIN32
std::wstring LockName(const std::string& session) { return L"Local\\CarverEngine.Recovery." + std::wstring(session.begin(), session.end()); }

std::shared_ptr<void> Lock(const std::string& session) { return {CreateMutexW(nullptr, FALSE, LockName(session).c_str()), CloseHandle}; }

bool Running(const std::string& session)
{
  const HANDLE lock = OpenMutexW(SYNCHRONIZE, FALSE, LockName(session).c_str());
  if (lock) CloseHandle(lock);
  return lock != nullptr;
}
#else
fs::path LockName(const std::string& session) { return fs::temp_directory_path() / ("CarverEngine.Recovery." + session); }

std::shared_ptr<void> Lock(const std::string& session)
{
  const int fd = open(LockName(session).c_str(), O_CREAT | O_RDWR, 0600);
  if (fd != -1) flock(fd, LOCK_EX | LOCK_NB);
  return {nullptr, [fd, session](void*) {
            if (fd == -1) return;
            unlink(LockName(session).c_str());
            close(fd);
          }};
}

bool Running(const std::string& session)
{
  const int fd = open(LockName(session).c_str(), O_RDWR);
  if (fd == -1) return false;
  const bool held = flock(fd, LOCK_EX | LOCK_NB) != 0;
  close(fd);
  return held;
}
#endif

}  // namespace

json RecoveryCopy::Data() const
{
  const auto text = ReadTextFile(path.string());
  if (!text) throw std::runtime_error("The file cannot be read.");
  return json::parse(text->substr(std::min(text->find('\n'), text->size())));
}

bool RecoveryCopy::Of(const std::string& file) const
{
  if (files.empty()) return false;
  std::error_code ec;
  return fs::path(file).lexically_normal() == fs::path(files.front()).lexically_normal() || fs::equivalent(file, files.front(), ec);
}

bool RecoveryCopy::NewerThanFiles() const
{
  for (const std::string& file : files) {
    std::error_code ec;
    const auto saved = fs::last_write_time(file, ec);
    if (!ec && saved > time) return false;
  }
  return true;
}

std::string RecoveryCopy::When() const
{
  using System = std::chrono::system_clock;
  const std::time_t at = System::to_time_t(System::now() - std::chrono::duration_cast<System::duration>(fs::file_time_type::clock::now() - time));
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &at);
#else
  localtime_r(&at, &local);
#endif
  char text[32];
  return {text, std::strftime(text, sizeof text, "%d %b %H:%M", &local)};
}

void RecoveryStore::Open(fs::path folder, double interval)
{
  folder_ = std::move(folder);
  interval_ = interval;
  char id[32];
  std::snprintf(id, sizeof id, "%llx-%08x", static_cast<unsigned long long>(std::time(nullptr)), std::random_device{}());
  session_ = id;
  alive_ = Lock(session_);
  std::error_code ec;
  fs::create_directories(folder_, ec);
  worker_ = std::jthread([this](std::stop_token stop) { Work(stop); });
}

void RecoveryStore::Update(const std::vector<Document>& documents, double now, bool settled)
{
  if (!On()) return;
  const bool unsaved = std::any_of(documents.begin(), documents.end(), [](const Document& d) { return d.unsaved; });
  if (!unsaved) since_.reset();
  else if (!since_) since_ = now;
  const bool write = settled && Due(now);
  Match(documents, write);
  if (write) since_ = now;
}

void RecoveryStore::WriteNow(const std::vector<Document>& documents)
{
  if (!On()) return;
  Match(documents, true);
  Wait();
}

void RecoveryStore::Clear()
{
  if (!On()) return;
  Match({}, false);
  since_.reset();
  Wait();
}

void RecoveryStore::Match(const std::vector<Document>& documents, bool write)
{
  std::erase_if(copies_, [&](const auto& copy) {
    const bool needed = std::any_of(documents.begin(), documents.end(),
        [&](const Document& d) { return d.unsaved && d.files.front() == copy.first; });
    if (!needed)
      Post([this, path = copy.second] {
        texts_.erase(path.string());
        fs::remove(path);
      });
    return !needed;
  });
  if (!write) return;
  for (const Document& d : documents)
    if (d.unsaved) Write(d);
}

void RecoveryStore::Write(const Document& document)
{
  const auto [copy, added] = copies_.try_emplace(document.files.front());
  if (added)
    copy->second = folder_ / (fs::path(document.files.front()).stem().string() + "-" + session_ + "-" + std::to_string(++written_) + ".recovery");
  json head{{"version", 1}, {"session", session_}, {"kind", document.kind}, {"title", document.title}, {"files", json::array()}};
  for (const std::string& file : document.files) head["files"].push_back(Utf8(file));
  Post([this, path = copy->second.string(), head = head.dump(-1, ' ', false, json::error_handler_t::replace), pack = document.copy()] {
    const std::string text = pack();
    const size_t hash = std::hash<std::string>{}(text);
    const auto known = texts_.find(path);
    if (known != texts_.end() && known->second == hash) return;
    if (!WriteFileAtomic(path, head + "\n" + text)) throw std::runtime_error("cannot write " + path);
    texts_[path] = hash;
    const std::lock_guard lock(mutex_);
    problem_.clear();
  });
}

void RecoveryStore::Post(std::function<void()> job)
{
  const std::lock_guard lock(mutex_);
  jobs_.push_back(std::move(job));
  changed_.notify_all();
}

void RecoveryStore::Work(std::stop_token stop)
{
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  std::unique_lock lock(mutex_);
  while (changed_.wait(lock, stop, [this] { return !jobs_.empty(); })) {
    const auto job = std::move(jobs_.front());
    jobs_.pop_front();
    busy_ = true;
    lock.unlock();
    std::string problem;
    try {
      job();
    } catch (const std::exception& e) {
      problem = std::string("No recovery copy: ") + e.what();
      SDL_Log("%s", problem.c_str());
    }
    lock.lock();
    if (!problem.empty()) problem_ = problem;
    busy_ = false;
    changed_.notify_all();
  }
}

void RecoveryStore::Wait()
{
  std::unique_lock lock(mutex_);
  changed_.wait(lock, [this] { return jobs_.empty() && !busy_; });
}

std::string RecoveryStore::Problem() const
{
  const std::lock_guard lock(mutex_);
  return problem_;
}

std::vector<RecoveryCopy> RecoveryStore::Left()
{
  std::vector<RecoveryCopy> found;
  if (!On()) return found;
  Wait();  // a removal may still be queued
  std::error_code ec;
  for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::directory_entry& entry = *it;
    if (entry.path().extension() != ".recovery") continue;
    try {
      std::ifstream in(entry.path(), std::ios::binary);
      std::string line;
      std::getline(in, line);
      const json head = json::parse(line);
      if (head.at("version") != 1) throw std::runtime_error("made by another version");
      RecoveryCopy copy{entry.path(), head.at("session"), head.at("kind"), head.at("title"), {}, entry.last_write_time()};
      if (copy.session == session_ || Running(copy.session)) continue;
      for (const json& file : head.at("files")) copy.files.push_back(FromUtf8(file));
      found.push_back(std::move(copy));
    } catch (const std::exception& e) {
      SDL_Log("Recovery copy left alone, %s: %s", entry.path().string().c_str(), e.what());
    }
  }
  std::sort(found.begin(), found.end(), [](const RecoveryCopy& a, const RecoveryCopy& b) { return a.time > b.time; });
  return found;
}

void RecoveryStore::Remove(const RecoveryCopy& copy)
{
  Post([path = copy.path] { fs::remove(path); });
}

std::vector<std::string> LostWork::Titles() const
{
  std::vector<std::string> titles;
  for (const Part& part : parts) titles.push_back(part.copy.title);
  return titles;
}

void LostWork::Restore() const
{
  for (const Part& part : parts) part.apply();
}

void LostWork::Remove(RecoveryStore& store) const
{
  for (const Part& part : parts) store.Remove(part.copy);
}

std::optional<LostWork> FindLostWork(RecoveryStore& store, const Recoverer& recover)
{
  LostWork lost;
  for (RecoveryCopy& copy : store.Left()) {
    if (!lost.parts.empty() && copy.session != lost.parts.front().copy.session) continue;
    try {
      auto apply = recover(copy);
      if (!apply) continue;
      if (!*apply) store.Remove(copy);
      else if (copy.NewerThanFiles()) lost.parts.push_back({std::move(copy), std::move(*apply)});
      else SDL_Log("Recovery copy of %s is older than its file and stays at %s", copy.title.c_str(), copy.path.string().c_str());
    } catch (const std::exception& e) {
      SDL_Log("Recovery copy left alone, %s: %s", copy.path.string().c_str(), e.what());
    }
  }
  if (lost.parts.empty()) return std::nullopt;
  return lost;
}

}  // namespace cave
