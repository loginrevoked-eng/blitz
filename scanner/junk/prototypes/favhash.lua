-- favicon-hash.lua
-- Scanner script: fetches the favicon over plain HTTP and reports its Shodan hash
-- (http.favicon.hash). Uses only the engine's `tcp` module, so no TLS: HTTPS
-- ports are not handled. Needs Lua 5.4 (integer bit ops, string.unpack).

local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local M32 = 0xFFFFFFFF

local PORTS = {
  [80] = true, [81] = true, [3000] = true, [5000] = true, [8000] = true,
  [8008] = true, [8080] = true, [8081] = true, [8888] = true, [9000] = true,
}

local MAX_REDIRECTS = 3

---------------------------------------------------------------------------
-- murmur3 x86 32-bit (seed 0), signed like mmh3.hash()
---------------------------------------------------------------------------
local function rotl(x, r)
  return ((x << r) | (x >> (32 - r))) & M32
end

local function murmur3_32(data)
  local c1, c2 = 0xcc9e2d51, 0x1b873593
  local h, len = 0, #data
  local nblocks = len // 4

  for i = 0, nblocks - 1 do
    local k = string.unpack("<I4", data, i * 4 + 1)
    k = (k * c1) & M32
    k = rotl(k, 15)
    k = (k * c2) & M32
    h = h ~ k
    h = rotl(h, 13)
    h = (h * 5 + 0xe6546b64) & M32
  end

  local tail, rem, k = nblocks * 4, len & 3, 0
  if rem >= 3 then k = k ~ (data:byte(tail + 3) << 16) end
  if rem >= 2 then k = k ~ (data:byte(tail + 2) << 8) end
  if rem >= 1 then
    k = k ~ data:byte(tail + 1)
    k = (k * c1) & M32
    k = rotl(k, 15)
    k = (k * c2) & M32
    h = h ~ k
  end

  h = h ~ len
  h = h ~ (h >> 16)
  h = (h * 0x85ebca6b) & M32
  h = h ~ (h >> 13)
  h = (h * 0xc2b2ae35) & M32
  h = h ~ (h >> 16)
  if h >= 0x80000000 then h = h - 0x100000000 end
  return h
end

-- base64 in Python encodebytes style: 76-char lines, each ending in \n
local B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

local function b64_encode(data)
  local out = {}
  for i = 1, #data, 3 do
    local a, b, c = data:byte(i, i + 2)
    local n = (a << 16) | ((b or 0) << 8) | (c or 0)
    local c1, c2, c3, c4 = (n >> 18) & 63, (n >> 12) & 63, (n >> 6) & 63, n & 63
    out[#out + 1] = B64:sub(c1 + 1, c1 + 1) .. B64:sub(c2 + 1, c2 + 1)
      .. (b and B64:sub(c3 + 1, c3 + 1) or "=")
      .. (c and B64:sub(c4 + 1, c4 + 1) or "=")
  end
  local s, lines = table.concat(out), {}
  for i = 1, #s, 76 do lines[#lines + 1] = s:sub(i, i + 75) .. "\n" end
  return table.concat(lines)
end

local function favicon_hash(data)
  return murmur3_32(b64_encode(data))
end

---------------------------------------------------------------------------
-- minimal HTTP/1.1 client on top of tcp.connect
---------------------------------------------------------------------------
local function dechunk(body)
  local out, pos = {}, 1
  while true do
    local eol = body:find("\r\n", pos, true)
    if not eol then break end
    local size = tonumber(body:sub(pos, eol - 1):match("^%x+") or "", 16)
    if not size or size == 0 then break end
    out[#out + 1] = body:sub(eol + 2, eol + 1 + size)
    pos = eol + 2 + size + 2
  end
  return table.concat(out)
end

-- returns status, headers (lowercase keys), body   |   nil, errmsg
local function http_get(ip, port, host, path)
  local sock, err = tcp.connect(ip, port)
  if not sock then
    log_debug("favicon HTTP connect to %s:%d failed: %s", ip, port, tostring(err))
    return nil, err
  end

  local req = table.concat({
    "GET " .. path .. " HTTP/1.1",
    "Host: " .. host,
    "User-Agent: Mozilla/5.0",
    "Accept: */*",
    "Connection: close",
    "", "",
  }, "\r\n")

  local ok, werr = sock:write(req)
  if not ok then
    sock:close()
    log_debug("favicon HTTP request to %s:%d%s failed: %s", ip, port, path, tostring(werr))
    return nil, werr
  end

  -- on a read timeout the 4th return value holds whatever already arrived
  local raw, rerr, _, partial = sock:read("a")
  sock:close()
  raw = raw or partial
  if not raw or raw == "" then
    log_debug("favicon HTTP response from %s:%d%s failed: %s", ip, port, path, tostring(rerr or "empty response"))
    return nil, rerr or "empty response"
  end

  local head_end = raw:find("\r\n\r\n", 1, true)
  if not head_end then
    log_debug("favicon HTTP response from %s:%d%s had malformed headers", ip, port, path)
    return nil, "malformed response"
  end
  local head, body = raw:sub(1, head_end - 1), raw:sub(head_end + 4)

  local status = tonumber(head:match("^HTTP/%d%.%d (%d%d%d)"))
  if not status then
    log_debug("favicon HTTP response from %s:%d%s had an invalid status line", ip, port, path)
    return nil, "bad status line"
  end

  local headers = {}
  for line in head:gmatch("[^\r\n]+") do
    local k, v = line:match("^([^:]+):%s*(.-)%s*$")
    if k then headers[k:lower()] = v end
  end

  if (headers["transfer-encoding"] or ""):lower():find("chunked", 1, true) then
    body = dechunk(body)
  end
  return status, headers, body
end

-- GET with same-origin redirect following. Returns status, headers, body, final_path
local function fetch(ip, port, host, path)
  for _ = 0, MAX_REDIRECTS do
    local status, headers, body = http_get(ip, port, host, path)
    if not status then return nil, headers end

    local loc = headers.location
    if status >= 300 and status < 400 and loc then
      local h, p = loc:match("^http://([^/]+)(/.*)$")
      if h then
        if h ~= host and h ~= ip then return nil, "cross-host redirect" end
        path = p
      elseif loc:match("^https?://") or loc:match("^//") then
        return nil, "cross-origin redirect"
      elseif loc:sub(1, 1) == "/" then
        path = loc
      else
        path = (path:match("^(.*/)") or "/") .. loc
      end
    else
      return status, headers, body, path
    end
  end
  return nil, "too many redirects"
end

---------------------------------------------------------------------------
-- favicon discovery
---------------------------------------------------------------------------
local function find_icon_href(html)
  for tag in html:gmatch("<[Ll][Ii][Nn][Kk]%s[^>]*>") do
    local rel = tag:match("%f[%w][Rr][Ee][Ll]%s*=%s*[\"']([^\"']*)[\"']")
    if rel then
      rel = rel:lower()
      if rel == "icon" or rel == "shortcut icon" then
        local href = tag:match("%f[%w][Hh][Rr][Ee][Ff]%s*=%s*[\"']([^\"']+)[\"']")
        if href then return href end
      end
    end
  end
end

-- href -> absolute path on this origin, or nil if it points elsewhere / is not fetchable
local function href_to_path(href, ip, host, base_path)
  if href:match("^data:") then return nil end
  local h, p = href:match("^http://([^/]+)(/.*)$")
  if h then return (h == host or h == ip) and p or nil end
  if href:match("^https?://") or href:match("^//") then return nil end
  if href:sub(1, 1) == "/" then return href end
  href = href:gsub("^%./", "")
  return (base_path:match("^(.*/)") or "/") .. href
end

local function get_icon(ip, port, host, path)
  local status, headers, body = fetch(ip, port, host, path)
  if status ~= 200 or not body or #body == 0 then return nil end
  -- many servers answer a missing icon with a 200 HTML page
  if (headers["content-type"] or ""):lower():find("text/html", 1, true) then return nil end
  return body
end

---------------------------------------------------------------------------
-- script interface
---------------------------------------------------------------------------
local function portrule(port)
  return PORTS[port] == true
end

local function action(target)
  local ip, port = target.ip, target.port
  local host = (port == 80) and ip or (ip .. ":" .. port)
  log_debug("favicon hash probe starting for %s:%d", ip, port)

  local candidates = {}

  local status, discovery_err, html, final_path = fetch(ip, port, host, "/")
  if status == 200 and html then
    local href = find_icon_href(html)
    local p = href and href_to_path(href, ip, host, final_path)
    if p then candidates[#candidates + 1] = p end
  elseif not status then
    log_debug("favicon discovery page at %s:%d failed: %s", ip, port, tostring(discovery_err))
  end
  candidates[#candidates + 1] = "/favicon.ico"

  for _, path in ipairs(candidates) do
    local data = get_icon(ip, port, host, path)
    if data then
      local hash = favicon_hash(data)
      log_info("favicon hash for %s:%d at %s: %d", ip, port, path, hash)
      return ("http.favicon.hash:%d (%s)"):format(hash, path)
    end
  end
  log_debug("no favicon found at %s:%d", ip, port)
end

return {portrule = portrule, action = action}
