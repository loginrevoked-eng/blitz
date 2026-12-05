-- wp-detect.lua
-- Ranked WordPress detection. Every signal has a weight; weights are summed
-- (capped) and the total picks a tier. Plain HTTP only (tcp module has no TLS).

local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local MAX_BODY = 262144
local MAX_REDIRECTS = 3
local ALWAYS_PROBE = true       -- false: only send confirm probes if "/" scored > 0

local CONFIRMED = 100
local LIKELY = 60
local POSSIBLE = 30
local SCORE_CAP = 200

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

-- returns hop {status, headers, body} | nil, err
local function http_get(ip, port, host, path)
    local sock, err = tcp.connect(ip, port)
    if not sock then return nil, err end

    local request = table.concat({
        "GET " .. path .. " HTTP/1.1",
        "Host: " .. host,
        "User-Agent: synblast-wpdetect/2.0",
        "Accept: */*",
        "Accept-Encoding: identity",
        "Connection: close",
        "", "",
    }, "\r\n")

    local ok, werr = sock:write(request)
    if not ok then sock:close(); return nil, werr end

    -- on a read timeout the 4th return value holds whatever already arrived
    local raw, rerr, _, partial = sock:read("a")
    sock:close()
    raw = raw or partial
    if not raw or raw == "" then return nil, rerr or "empty response" end
    raw = raw:sub(1, MAX_BODY)

    local head_end = raw:find("\r\n\r\n", 1, true)
    if not head_end then return nil, "malformed response" end
    local head, body = raw:sub(1, head_end - 1), raw:sub(head_end + 4)

    local status = tonumber(head:match("^HTTP/%d%.%d (%d%d%d)"))
    if not status then return nil, "bad status line" end

    local headers = {}
    for line in head:gmatch("[^\r\n]+") do
        local k, v = line:match("^([^:]+):%s*(.-)%s*$")
        if k then
            k = k:lower()
            headers[k] = headers[k] and (headers[k] .. "\n" .. v) or v   -- keeps repeated Set-Cookie
        end
    end

    if (headers["transfer-encoding"] or ""):lower():find("chunked", 1, true) then
        body = dechunk(body)
    end
    return { status = status, headers = headers, body = body }
end

local function same_origin_path(loc, ip, host, cur)
    local h, p = loc:match("^http://([^/]+)(/.*)$")
    if not h then
        h = loc:match("^http://([^/]+)$")
        p = "/"
    end
    if h then return (h == host or h == ip) and p or nil end
    if loc:match("^https?://") or loc:match("^//") then return nil end
    if loc:sub(1, 1) == "/" then return loc end
    return (cur:match("^(.*/)") or "/") .. loc
end

-- Follows same-origin redirects. Returns every hop (so redirect headers still
-- score), or nil, err when the very first request fails. A redirect to another
-- origin ends the chain with that redirect as the last hop.
local function fetch(ip, port, host, path)
    local hops = {}
    for _ = 0, MAX_REDIRECTS do
        local hop, err = http_get(ip, port, host, path)
        if not hop then
            if #hops == 0 then return nil, err end
            return hops
        end
        hops[#hops + 1] = hop

        local loc = hop.headers.location
        if hop.status >= 300 and hop.status < 400 and loc then
            local nxt = same_origin_path(loc, ip, host, path)
            if not nxt then return hops end
            path = nxt
        else
            return hops
        end
    end
    return hops
end

---------------------------------------------------------------------------
-- scoring
---------------------------------------------------------------------------
-- st.hits[name] = weight (best weight wins per name, so repeats do not stack)
local function hit(st, name, weight)
    if (st.hits[name] or 0) < weight then st.hits[name] = weight end
end

local function total_score(st)
    local t = 0
    for _, w in pairs(st.hits) do t = t + w end
    return math.min(t, SCORE_CAP)
end

local function tier_of(score)
    if score >= CONFIRMED then return "confirmed" end
    if score >= LIKELY then return "likely" end
    if score >= POSSIBLE then return "possible" end
    return nil
end

-- attribute value from an already-lowercased tag, either quote style
local function attr(tag, name)
    local key = "%f[%w_%-]" .. name .. "%s*="
    return tag:match(key .. '%s*"([^"]*)"') or tag:match(key .. "%s*'([^']*)'")
end

local function score_headers(st, hop)
    local h = hop.headers

    local pingback = (h["x-pingback"] or ""):lower()
    if pingback:find("xmlrpc.php", 1, true) then hit(st, "X-Pingback", 60) end

    if (h["x-redirect-by"] or ""):lower():find("wordpress", 1, true) then
        hit(st, "X-Redirect-By: WordPress", 70)
    end

    for name in pairs(h) do
        if name:match("^x%-wp%-") then hit(st, "X-WP-* header", 90) end
    end

    local link = (h["link"] or ""):lower()
    if link:find("api.w.org", 1, true) then hit(st, "Link: api.w.org", 70) end
    if link:find("rel=\"shortlink\"", 1, true) and link:find("%?p=%d+") then
        hit(st, "Link: shortlink ?p=", 25)
    end

    local cookies = (h["set-cookie"] or ""):lower()
    if cookies:find("wordpress_", 1, true) or cookies:find("wp-settings-", 1, true)
        or cookies:find("wp_lang", 1, true) then
        hit(st, "WordPress cookie", 50)
    end

    local powered = (h["x-powered-by"] or ""):lower()
    if powered:find("wp engine", 1, true) or powered:find("wordpress", 1, true) then
        hit(st, "X-Powered-By hosting", 30)
    end

    local loc = (h["location"] or ""):lower()
    if loc:find("wp-login.php", 1, true) or loc:find("/wp-admin", 1, true)
        or loc:find("wp-signup.php", 1, true) then
        hit(st, "redirect to wp-login/wp-admin", 70)
    end
end

local function score_body(st, body)
    body = body:gsub("\\/", "/")            -- JSON-escaped slashes
    local lb = body:lower()

    for tag in lb:gmatch("<meta%s[^>]*>") do
        if attr(tag, "name") == "generator" then
            local content = attr(tag, "content") or ""
            if content:find("^wordpress") then
                hit(st, "generator meta", 80)
                st.version = st.version or content:match("^wordpress%s+([%d%.]+)")
            elseif content:find("woocommerce", 1, true) or content:find("elementor", 1, true)
                or content:find("yoast", 1, true) then
                hit(st, "WP plugin generator meta", 30)
            end
        end
    end

    for tag in lb:gmatch("<link%s[^>]*>") do
        local rel = attr(tag, "rel") or ""
        local href = attr(tag, "href") or ""
        if rel:find("api.w.org", 1, true) then hit(st, "link rel api.w.org", 60) end
        if rel == "edituri" and href:find("xmlrpc.php?rsd", 1, true) then
            hit(st, "EditURI xmlrpc rsd", 40)
        end
        if rel == "shortlink" and href:find("%?p=%d+") then hit(st, "shortlink ?p=", 25) end
        if href:find("/wp-json/", 1, true) then hit(st, "wp-json link", 15) end
    end

    -- Asset paths, grouped per host so one hotlinked image on a non-WP page
    -- cannot score like a site that serves its own theme/plugin files.
    local by_host = {}
    local function note(token, strong)
        local h = token:match("^https?://([^/]+)") or token:match("^//([^/]+)") or ""
        local g = by_host[h]
        if not g then g = { strong = {}, weak = {}, ns = 0, nw = 0 }; by_host[h] = g end
        local set, key = strong and g.strong or g.weak, strong and "ns" or "nw"
        if not set[token] then set[token] = true; g[key] = g[key] + 1 end
    end

    for token in lb:gmatch("[^%s\"'()<>,]*/wp%-content/[^%s\"'()<>,]*") do
        local kind = token:match("/wp%-content/(%a+)")
        note(token, kind == "themes" or kind == "plugins" or kind == "mu-plugins")
    end
    for token in lb:gmatch("[^%s\"'()<>,]*/wp%-includes/[^%s\"'()<>,]*") do
        note(token, true)
    end

    local best_strong, best_weak = 0, 0
    for _, g in pairs(by_host) do
        if g.ns > best_strong then best_strong = g.ns end
        if g.nw > best_weak then best_weak = g.nw end
    end
    if best_strong >= 3 then hit(st, "theme/plugin/includes assets", 45)
    elseif best_strong >= 1 then hit(st, "theme/plugin/includes asset", 20) end
    if best_weak >= 3 then hit(st, "wp-content uploads", 15)
    elseif best_weak >= 1 then hit(st, "wp-content upload", 5) end

    if lb:find("wp%-singular") or lb:find("wp%-block%-") or lb:find("wp%-embed") then
        hit(st, "WP css classes", 30)
    end
end

---------------------------------------------------------------------------
-- confirming probes (cheapest, most decisive first). Signatures check body
-- text, so servers that answer 200 to everything do not score.
---------------------------------------------------------------------------
local function check_login(st, hop)
    if hop.status ~= 200 then return end
    local b = hop.body:lower()
    if b:find("user_login", 1, true) and b:find("wp-submit", 1, true) then
        hit(st, "wp-login.php form", 100)
    end
end

local function check_json(st, hop)
    local b = hop.body:lower()
    if hop.status == 200 and b:find("\"namespaces\"", 1, true) and b:find("wp/v2", 1, true) then
        hit(st, "wp-json index", 100)
    elseif (hop.status == 401 or hop.status == 403) and b:find("\"code\":\"rest_", 1, true) then
        hit(st, "wp-json rest error", 70)
    end
end

local function check_xmlrpc(st, hop)
    if hop.body:lower():find("xml-rpc server accepts post requests only", 1, true) then
        hit(st, "xmlrpc.php banner", 100)
    end
end

local PROBES = {
    { path = "/wp-login.php", check = check_login },
    { path = "/wp-json/",     check = check_json },
    { path = "/xmlrpc.php",   check = check_xmlrpc },
}

---------------------------------------------------------------------------
-- script interface
---------------------------------------------------------------------------
local function portrule(port)
    return port == 80 or port == 8000 or port == 8080 or port == 8888
end

local function action(target)
    local ip, port = target.ip, target.port
    local host = (port == 80) and ip or (ip .. ":" .. port)
    local st = { hits = {}, version = nil }

    local hops, err = fetch(ip, port, host, "/")
    if not hops then
        log_debug("wp-detect %s:%d request failed: %s", ip, port, tostring(err))
        return nil
    end

    for _, hop in ipairs(hops) do score_headers(st, hop) end
    local last = hops[#hops]
    if last.body and #last.body > 0 then score_body(st, last.body) end

    if total_score(st) < CONFIRMED and (ALWAYS_PROBE or total_score(st) > 0) then
        for _, p in ipairs(PROBES) do
            local probe_hops = fetch(ip, port, host, p.path)
            if probe_hops then p.check(st, probe_hops[#probe_hops]) end
            if total_score(st) >= CONFIRMED then break end
        end
    end

    local score = total_score(st)
    local tier = tier_of(score)
    if not tier then
        log_debug("wp-detect %s:%d no WordPress (score %d)", ip, port, score)
        return nil
    end

    local ranked = {}
    for name, w in pairs(st.hits) do ranked[#ranked + 1] = { name = name, w = w } end
    table.sort(ranked, function(a, b)
        if a.w ~= b.w then return a.w > b.w end
        return a.name < b.name
    end)

    local parts = {}
    for i = 1, math.min(#ranked, 5) do
        parts[#parts + 1] = ("%s(%d)"):format(ranked[i].name, ranked[i].w)
    end

    local result = ("WordPress [%s] score=%d%s | %s"):format(
        tier, score, st.version and (" v" .. st.version) or "", table.concat(parts, ", "))
    if tier ~= "possible" then log_info("%s:%d %s", ip, port, result) end
    return result
end

return { portrule = portrule, action = action }
