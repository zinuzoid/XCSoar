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
#ifndef WEATHER_SKYSIGHTREQUEST_HPP
#define WEATHER_SKYSIGHTREQUEST_HPP

#include "APIGlue.hpp"
#include "thread/StandbyThread.hpp"
#include "util/tstring.hpp"

#include "system/Path.hpp"
#include "system/FileUtil.hpp"

// #include "Net/HTTP/Session.hpp"
#include "lib/curl/Request.hxx"
#include "lib/curl/Handler.hxx"

#include "io/FileLineReader.hpp"

#include <stdexcept>
#include <memory>

class SkysightRequestError : public std::runtime_error {
public:
  SkysightRequestError() : std::runtime_error("Skysight request error") {}
  explicit SkysightRequestError(const char *msg) : std::runtime_error(msg) {}
};

struct SkysightRequest {
public:
  enum class Status {Idle, Busy, Complete, Error, EmergencyStop};

  SkysightRequest(const SkysightRequestArgs _args): args(_args) {};
  bool Process();

  SkysightCallType GetType();
  void SetCredentials(const TCHAR *_key, const TCHAR *_username = nullptr,
                      const TCHAR *_password = nullptr);

  class FileHandler final: public CurlResponseHandler {
    FILE *file;
    size_t received = 0;
    unsigned header_status = 0;
    Mutex mutex;
    Cond cond;

    std::exception_ptr error;

    bool done = false;

  public:
    FileHandler(FILE *_file): file(_file) {};
    // void DataReceived(const void *data, size_t length) override;
    // void ResponseReceived(int64_t content_length) override;
    size_t GetReceived() const;
    unsigned GetHeaderStatus() const;
    void OnData(std::span<const std::byte> data) override;
    void OnHeaders(unsigned status, Curl::Headers &&headers) override;
    void OnEnd() override;
    void OnError(std::exception_ptr e) noexcept override;
    void Wait();
  };

  class BufferHandler final: public CurlResponseHandler {
    std::unique_ptr<uint8_t[]> buffer;
    const size_t max_size;
    size_t received = 0;
    unsigned header_status = 0;
    bool overflow = false;
    Mutex mutex;
    Cond cond;

    std::exception_ptr error;

    bool done = false;
    
  public:
    explicit BufferHandler(size_t _max_size):
      buffer(std::make_unique<uint8_t[]>(_max_size)),
      max_size(_max_size) {}
    size_t GetReceived() const;
    unsigned GetHeaderStatus() const;
    bool HasOverflow() const;
    const uint8_t *GetBuffer() const { return buffer.get(); }
    void OnData(std::span<const std::byte> data) override;
    void OnHeaders(unsigned status, Curl::Headers &&headers) override;
    void OnEnd() override;
    void OnError(std::exception_ptr e) noexcept override;
    void Wait();
  };

protected:
  const SkysightRequestArgs args;
  tstring key, username, password;
  Status RequestToFile();
  Status RequestToBuffer(tstring &response);
};

struct SkysightAsyncRequest final:
  public SkysightRequest, public StandbyThread {
public:
  SkysightAsyncRequest(const SkysightRequestArgs _args):
    SkysightRequest(_args), StandbyThread("SkysightAPIRequest"),
    status(Status::Idle) {};

  Status GetStatus();

  void Process();
  void Done();

  tstring GetMessage();

  SkysightCallType GetType();
  void SetCredentials(const TCHAR *_key, const TCHAR *_username = nullptr,
                      const TCHAR *_password = nullptr);

  void TriggerNullCallback(tstring &&ErrText);
  
protected:
  Status status;
  void Tick() noexcept override;
};

#endif
