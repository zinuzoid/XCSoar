/*
Copyright_License {

  XCSoar Glide Computer - http://www.xcsoar.org/
  Copyright (C) 2000-2016 The XCSoar Project
  A detailed list of copyright holders can be found in the file "AUTHORS".

  This program is free software; you can redistribute it and/or
  modify it under the terms of the GNU General Public License
  as published by the Free Software Foundation; either version 2
  of the License, or (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program; if not, write to the Free Software
  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
}
*/

#include "Request.hpp"
#include "APIGlue.hpp"
#include "SkysightAPI.hpp"
#include "thread/StandbyThread.hpp"
#include "system/Path.hpp"
#include "system/FileUtil.hpp"
#include "net/http/Init.hpp"
#include "lib/curl/Request.hxx"
#include "lib/curl/Handler.hxx"
#include "io/FileLineReader.hpp"
#include "LogFile.hpp"
#include "util/StaticString.hxx"
#include "lib/curl/Slist.hxx"
#include "util/ScopeExit.hxx"
#include "Version.hpp"

void
SkysightRequest::FileHandler::OnData(std::span<const std::byte> data)
{
  size_t written = fwrite(data.data(), sizeof(std::byte), data.size(), file);
  if (written != (size_t)data.size())
    throw SkysightRequestError("Failed to write response data to file");

  received += written;
}

void
SkysightRequest::FileHandler::OnHeaders(unsigned status,
    __attribute__((unused)) Curl::Headers &&headers) {
  std::string content_encoding;
  if(auto it = headers.find("content-encoding"); it != headers.end()) {
    content_encoding = it->second.data();
  }
  LogFormat("FileHandler::OnHeaders status:%d content-encoding:%s", status, content_encoding.data());
  header_status = status;
}

void
SkysightRequest::FileHandler::OnEnd() {
  const std::lock_guard<Mutex> lock(mutex);
  done = true;
  cond.notify_one();
}

void
SkysightRequest::FileHandler::OnError(std::exception_ptr e) noexcept {
  LogFormat("FileHandler::OnError");
  LogError(e);
  const std::lock_guard<Mutex> lock(mutex);
  error = std::move(e);
  done = true;
  cond.notify_one();
}

void
SkysightRequest::FileHandler::Wait() {
  std::unique_lock<Mutex> lock(mutex);
  cond.wait(lock, [this]{ return done; });

  if (error)
    std::rethrow_exception(error);
}

size_t
SkysightRequest::FileHandler::GetReceived() const
{
  return received;
}

unsigned
SkysightRequest::FileHandler::GetHeaderStatus() const
{
  return header_status;
}

size_t
SkysightRequest::BufferHandler::GetReceived() const
{
  return received;
}

unsigned
SkysightRequest::BufferHandler::GetHeaderStatus() const
{
  return header_status;
}

void
SkysightRequest::BufferHandler::OnData(std::span<const std::byte> data)
{
  if(received + data.size() >= max_size) {
    LogFormat("BufferHandler::OnData received + data.size(): %zu is bigger "
              "than max_size: %zu, aborting request.",
              received + data.size(), max_size);
    overflow = true;
    throw SkysightRequestError("Response too large for buffer");
  }
  memcpy(buffer.get() + received, data.data(), data.size());
  received += data.size();
}

bool
SkysightRequest::BufferHandler::HasOverflow() const
{
  return overflow;
}

void
SkysightRequest::BufferHandler::OnHeaders(unsigned status,
    __attribute__((unused)) Curl::Headers &&headers) {
  LogFormat("BufferHandler::OnHeaders status:%d", status);
  header_status = status;
}

void
SkysightRequest::BufferHandler::OnEnd() {
  const std::lock_guard<Mutex> lock(mutex);
  done = true;
  cond.notify_one();
}

void
SkysightRequest::BufferHandler::OnError(std::exception_ptr e) noexcept {
  LogFormat("BufferHandler::OnError");
  LogError(e);
  const std::lock_guard<Mutex> lock(mutex);
  error = std::move(e);
  done = true;
  cond.notify_one();
}

void
SkysightRequest::BufferHandler::Wait() {
  std::unique_lock<Mutex> lock(mutex);
  cond.wait(lock, [this]{ return done; });

  if (error)
    std::rethrow_exception(error);
}

SkysightRequest::Status
SkysightAsyncRequest::GetStatus()
{
  std::lock_guard<Mutex> lock(mutex);
  Status s = status;
  return s;
}

SkysightCallType
SkysightRequest::GetType()
{
  return args.calltype;
}

void
SkysightRequest::SetCredentials(const TCHAR *_key, const TCHAR *_username, 
				const TCHAR *_password)
{
  key = _key;
  if(_username != nullptr)
    username = _username;
  if(_password)
    password = _password;
}

SkysightCallType
SkysightAsyncRequest::GetType()
{
  std::lock_guard<Mutex> lock(mutex);
  SkysightCallType ct = args.calltype;
  return ct;
}

void
SkysightAsyncRequest::SetCredentials(const TCHAR *_key,
				     const TCHAR *_username,
				     const TCHAR *_password)
{
  std::lock_guard<Mutex> lock(mutex);
  SkysightRequest::SetCredentials(_key, _username, _password);
}

void
SkysightAsyncRequest::TriggerNullCallback(tstring &&ErrText)
{
  if(args.cb)
    args.cb(ErrText.c_str(), false, args.layer.c_str(), args.from);
}

bool
SkysightRequest::Process()
{
  return RequestToFile() == Status::Complete;
}

tstring
SkysightAsyncRequest::GetMessage()
{
  std::lock_guard<Mutex> lock(mutex);
  tstring msg = tstring (_T("Downloading ")) + args.layer;
  return msg;
}

void
SkysightAsyncRequest::Process()
{
  std::lock_guard<Mutex> lock(mutex);
  if (IsBusy()) return;
  Trigger();
}

void
SkysightAsyncRequest::Tick() noexcept
{
  status = Status::Busy;

  mutex.unlock();

  try {
    tstring resultStr;

    if (args.to_file) {
      status = RequestToFile();
      resultStr = args.path.c_str();
    } else {
      status = RequestToBuffer(resultStr);
    }

    if (status == Status::Complete) {
      SkysightAPI::ParseResponse(resultStr.c_str(), true, args);
    } else if(status == Status::EmergencyStop) {
      LogFormat("Emergency stop response: %s", resultStr.c_str());
      SkysightAPI::ParseResponse(_T("Received 429 EmergencyStop signal from Skysight."),
      false, args);
    } else {
      SkysightAPI::ParseResponse(_T("Could not fetch data from Skysight server."),
                                 false, args);
    }
  } catch (const std::exception &e) {
    LogFormat("SkysightAsyncRequest::Tick error: %s", e.what());
    status = Status::Error;
  } catch (...) {
    LogFormat("SkysightAsyncRequest::Tick unknown error");
    status = Status::Error;
  }

  mutex.lock();
}

void
SkysightAsyncRequest::Done()
{
  StandbyThread::LockStop();
}

SkysightRequest::Status
SkysightRequest::RequestToFile()
{
  LogFormat("Connecting to %s for %s with key:%s user-agent:%s", args.url.c_str(), args.path.c_str(), key.c_str(), XCSoar_ProductToken);

  Path final_path = Path(args.path.c_str());
  AllocatedPath temp_path = final_path.WithSuffix(".dltemp");

  if (!File::Delete(temp_path) && File::ExistsAny(temp_path))
    return Status::Error;

  FILE *file = _tfopen(temp_path.c_str(), _T("wb"));
  if (file == nullptr)
    return Status::Error;

  /* capture by reference: the explicit fclose() below resets "file" to
     nullptr, and this guard must see that or it closes it again */
  AtScopeExit(&file) {
    if (file != nullptr)
      fclose(file);
  };

  bool success = true;
  FileHandler handler(file);
  CurlRequest request(*Net::curl, args.url.c_str(), handler);
  CurlSlist request_headers;

  char api_key_buffer[4096];
  snprintf(api_key_buffer, sizeof(api_key_buffer), "%s: %s", "X-API-Key", key.c_str());
  request_headers.Append(api_key_buffer);
  snprintf(api_key_buffer, sizeof(api_key_buffer), "%s: %s", "User-Agent", XCSoar_ProductToken);
  request_headers.Append(api_key_buffer);

  tstring pBody;
  if (username.length() && password.length()) {
    char content_type_buffer[4096];
    snprintf(content_type_buffer, sizeof(content_type_buffer), "%s: %s", "Content-Type", "application/json");
    request_headers.Append(content_type_buffer);
    NarrowString<1024> creds;
    creds.Format("{\"username\":\"%s\",\"password\":\"%s\"}", username.c_str(), password.c_str());
    pBody = creds.c_str();
    request.SetRequestBody(pBody.c_str(), pBody.length());
    request.SetFailOnError(false);
  }

  request.SetRequestHeaders(request_headers.Get());
  request.SetAcceptEncoding("gzip");
  request.SetVerifyPeer(false);

  try {
    request.StartIndirect();
    handler.Wait();
  } catch (const std::exception &exc) {
    LogFormat("SkysightRequest failed: %s", exc.what());
    success = false;
  }

  /* we run on the SkysightAsyncRequest thread, so the easy handle must
     be removed from the multi handle on the curl event loop thread
     before ~CurlRequest() destroys it */
  request.StopIndirect();

  if (fclose(file) != 0)
    success = false;
  file = nullptr;

  /* curl reports a transfer as successful regardless of the HTTP status,
     so an error page would otherwise replace the (possibly still good)
     file at final_path; redirects are not followed, so only 2xx carries
     the requested data */
  const unsigned header_status = handler.GetHeaderStatus();
  if (success && (header_status < 200 || header_status >= 300)) {
    LogFormat("SkysightRequest::RequestToFile HTTP status %u, discarding response", header_status);
    success = false;
  }

  if (!success) File::Delete(temp_path);

  if (header_status == 429) {
    // Skysight asked us to stop the session if 429 was returned
    LogFormat("SkysightRequest::RequestToFile Received 429 EmergencyStop signal from Skysight.");
    return Status::EmergencyStop;
  }

  if (success) {
    if (!File::Delete(final_path) && File::ExistsAny(final_path)) {
      File::Delete(temp_path);
      return Status::Error;
    }
    std::rename(temp_path.c_str(), args.path.c_str());
    LogFormat("SkysightRequest::RequestToFile received: %zu", handler.GetReceived());
    
  }
  return success ? Status::Complete : Status::Error;
}

SkysightRequest::Status
SkysightRequest::RequestToBuffer(tstring &response)
{
  LogFormat("Connecting to %s for %s with key:%s user-agent:%s", args.url.c_str(), args.path.c_str(), key.c_str(), XCSoar_ProductToken);

  bool success = true;

  static constexpr size_t kBufferSize = 1024 * 100;
  BufferHandler handler(kBufferSize);
  CurlRequest request(*Net::curl, args.url.c_str(), handler);
  CurlSlist request_headers;

  char api_key_buffer[4096];
  snprintf(api_key_buffer, sizeof(api_key_buffer), "%s: %s", "X-API-Key", key.c_str());
  request_headers.Append(api_key_buffer);
  snprintf(api_key_buffer, sizeof(api_key_buffer), "%s: %s", "User-Agent", XCSoar_ProductToken);
  request_headers.Append(api_key_buffer);

  tstring pBody;
  if (username.length() && password.length()) {
    char content_type_buffer[4096];
    snprintf(content_type_buffer, sizeof(content_type_buffer), "%s: %s", "Content-Type", "application/json");
    request_headers.Append(content_type_buffer);
    NarrowString<1024> creds;
    creds.Format("{\"username\":\"%s\",\"password\":\"%s\"}",
		 username.c_str(), password.c_str());
    pBody = creds.c_str();
    request.SetRequestBody(pBody.c_str(), pBody.length());
  }

  /* CURLOPT_FAILONERROR must stay off here: with it on, curl routes
     4xx/5xx responses straight to OnError before OnHeaders ever runs,
     so the 429 rate-limit status below would never be observed. */
  request.SetFailOnError(false);

  request.SetRequestHeaders(request_headers.Get());
  request.SetVerifyPeer(false);

  try {
    request.StartIndirect();
    handler.Wait();
  } catch (const std::exception &exc) {
    success = false;
  }

  /* see RequestToFile() */
  request.StopIndirect();

  if (handler.HasOverflow()) {
    LogFormat("SkysightRequest::RequestToBuffer response exceeded buffer size");
    return Status::Error;
  }

  const auto *buf = reinterpret_cast<const char *>(handler.GetBuffer());
  response = tstring(buf, buf + handler.GetReceived());

  const unsigned header_status = handler.GetHeaderStatus();
  if (header_status == 429) {
    // Skysight asked us to stop the session if 429 was returned
    LogFormat("SkysightRequest::RequestToBuffer Received 429 EmergencyStop signal from Skysight.");
    return Status::EmergencyStop;
  }

  if (header_status >= 400)
    success = false;

  return success ? Status::Complete : Status::Error;
}
