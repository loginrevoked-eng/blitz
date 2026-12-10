local log_debug = logger.core_logger_debug

local function portrule(port)
    return port == 80 or port == 8080 or port == 443 or port == 8443
end

local function has_iis_and_aspnet(response)
    -- Isolate the HTTP headers block (before the blank line)
    local headers = response:match("^(.-)\r?\n\r?\n") or response
    headers = headers:lower()

    -- Check for IIS marker
    local has_iis = headers:find("\nserver:%s*microsoft%-iis", 1) ~= nil

    -- Check for ASP.NET markers (headers or session/antiforgery cookies)
    local has_aspnet = headers:find("\nx%-powered%-by:[^\r\n]*asp%.net", 1) ~= nil
        or headers:find("\nx%-aspnet%-version:", 1) ~= nil
        or headers:find("\nx%-aspnetmvc%-version:", 1) ~= nil
        or headers:find("\nset%-cookie:[^\r\n]*asp%.net_sessionid=", 1) ~= nil
        or headers:find("\nset%-cookie:[^\r\n]*%.aspnetcore%.", 1) ~= nil
        or headers:find("\nset%-cookie:[^\r\n]*__requestverificationtoken=", 1) ~= nil

    return has_iis and has_aspnet
end

local function probe_target(target, use_tls)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        return nil, err
    end

    if use_tls then
        local ok, tls_err = sock:start_tls(target.ip, false)
        if not ok then
            sock:close()
            return nil, tls_err
        end
    end

    local request = "GET / HTTP/1.1\r\nHost: " .. target.ip .. "\r\nConnection: close\r\n\r\n"
    local sent, write_err = sock:write(request)
    if not sent then
        sock:close()
        return nil, write_err
    end

    local response, read_err, read_code, partial = sock:read()
    if not response and read_code == "TIMEOUT" then
        response = partial
    end
    sock:close()

    if not response or response == "" then
        return nil, read_err or "empty response"
    end

    if not response:match("^HTTP/%d%.%d %d%d%d") then
        return nil, "no HTTP status line"
    end

    return has_iis_and_aspnet(response)
end

-- Returns: found (bool), is_tls (bool), err (string|nil)
local function detect_iis_aspnet(target)
    local found, err = probe_target(target, true)
    if found ~= nil then
        return found, true
    end

    log_debug("HTTP TLS probe to %s:%d failed: %s; trying plain HTTP", target.ip, target.port, tostring(err))
    found, err = probe_target(target, false)
    if found ~= nil then
        return found, false
    end

    return false, false, err
end

local function action(target)
    local found, is_tls, err = detect_iis_aspnet(target)
    local transport = is_tls and "tls" or "plain"

    if err then
        log_debug("HTTP probe %s:%d failed: %s", target.ip, target.port, tostring(err))
    elseif found then
        log_debug("IIS + ASP.NET detected on %s:%d over %s", target.ip, target.port, transport)
    else
        log_debug("IIS + ASP.NET not found on %s:%d over %s", target.ip, target.port, transport)
    end
end

return {portrule = portrule, action = action}
