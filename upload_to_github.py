#!/usr/bin/env python3
"""
Clone Hero PS4 — Zero-Dependency GitHub Direct Uploader & Release Publisher
Uploads source code, highways, assets, and .pkg binary directly via the GitHub REST API.
No 'git' command or external pip packages required (uses pure Python 3 standard library).
"""

import os
import sys
import json
import base64
import urllib.request
import urllib.error
import mimetypes

GITHUB_USER = "rieuxmin"
REPO_NAME = "Clone-Hero-PS4"
API_BASE = "https://api.github.com"

def prompt_token():
    token = os.environ.get("GITHUB_TOKEN", "").strip()
    if not token:
        print("=" * 66)
        print("=== Clone Hero PS4 — GitHub Direct Publisher (No Git Required) ===")
        print("=" * 66)
        print(f"Target: https://github.com/{GITHUB_USER}/{REPO_NAME}")
        print("\nTo upload to GitHub without git, a Personal Access Token is needed.")
        print("Generate one in 30 seconds at:")
        print("  https://github.com/settings/tokens/new")
        print("Check 'repo' (Full control of private/public repositories).")
        print("-" * 66)
        token = input("Paste your GitHub Token (or press Enter to exit): ").strip()
        if not token:
            print("[-] No token provided. Exiting.")
            sys.exit(1)
    return token

def api_req(url, token, data=None, method=None, headers_extra=None):
    headers = {
        "Authorization": f"Bearer {token}",
        "Accept": "application/vnd.github.v3+json",
        "User-Agent": "CloneHeroPS4-Uploader"
    }
    if headers_extra:
        headers.update(headers_extra)
        
    req_data = None
    if data is not None:
        if isinstance(data, (dict, list)):
            req_data = json.dumps(data).encode("utf-8")
            headers["Content-Type"] = "application/json"
        elif isinstance(data, (bytes, bytearray)):
            req_data = data
        elif isinstance(data, str):
            req_data = data.encode("utf-8")

    req = urllib.request.Request(url, data=req_data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req) as resp:
            content = resp.read()
            if content:
                try:
                    return json.loads(content.decode("utf-8"))
                except Exception:
                    return content
            return {}
    except urllib.error.HTTPError as e:
        err_body = e.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"HTTP {e.code} on {url}: {err_body}")

def ensure_repo(token):
    print(f"[+] Checking if repository '{GITHUB_USER}/{REPO_NAME}' exists...")
    try:
        api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}", token)
        print(f"[+] Repository '{GITHUB_USER}/{REPO_NAME}' exists.")
    except Exception:
        print(f"[*] Repository not found. Creating 'https://github.com/{GITHUB_USER}/{REPO_NAME}'...")
        payload = {
            "name": REPO_NAME,
            "description": "Native OpenOrbis PS4 port of Clone Hero / Guitar Hero (C++17, 1080p60, Zero-Stall Audio, USB Guitar)",
            "private": False,
            "has_issues": True,
            "has_wiki": True
        }
        api_req(f"{API_BASE}/user/repos", token, data=payload, method="POST")
        print(f"[+] Successfully created repository: https://github.com/{GITHUB_USER}/{REPO_NAME}")

def get_files_to_upload(root_dir):
    ignore_extensions = {".o", ".elf", ".oelf", ".bin", ".prx", ".zip", ".tar", ".gz", ".tmp"}
    ignore_dirs = {"build", ".git", "__pycache__", "opus-1.4"}
    
    upload_list = []
    for cur_root, dirs, files in os.walk(root_dir):
        dirs[:] = [d for d in dirs if d not in ignore_dirs]
        for f in sorted(files):
            ext = os.path.splitext(f)[1].lower()
            if ext in ignore_extensions:
                continue
            full_path = os.path.join(cur_root, f)
            rel_path = os.path.relpath(full_path, root_dir)
            if rel_path.startswith("."):
                if rel_path not in {".build_version", ".gitignore"}:
                    continue
            upload_list.append((full_path, rel_path))
    return upload_list

def upload_tree_and_commit(token, root_dir, version_str):
    files = get_files_to_upload(root_dir)
    print(f"[+] Found {len(files)} files to upload to GitHub...")
    
    tree_items = []
    for full_path, rel_path in files:
        sys.stdout.write(f"\r  -> Staging: {rel_path[:48]:<48}")
        sys.stdout.flush()
        
        with open(full_path, "rb") as fp:
            raw_bytes = fp.read()
            
        is_binary = b"\x00" in raw_bytes[:1024]
        if is_binary:
            blob_payload = {
                "content": base64.b64encode(raw_bytes).decode("ascii"),
                "encoding": "base64"
            }
        else:
            try:
                blob_payload = {
                    "content": raw_bytes.decode("utf-8"),
                    "encoding": "utf-8"
                }
            except UnicodeDecodeError:
                blob_payload = {
                    "content": base64.b64encode(raw_bytes).decode("ascii"),
                    "encoding": "base64"
                }
                
        blob_res = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/blobs", token, data=blob_payload, method="POST")
        blob_sha = blob_res["sha"]
        
        mode = "100755" if (rel_path.endswith(".sh") or rel_path.endswith(".py")) else "100644"
        tree_items.append({
            "path": rel_path.replace("\\", "/"),
            "mode": mode,
            "type": "blob",
            "sha": blob_sha
        })
    print("\n[+] All blobs generated.")
    
    # Create git tree
    print("[+] Creating Git tree...")
    tree_res = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/trees", token, data={"tree": tree_items}, method="POST")
    tree_sha = tree_res["sha"]
    
    # Check parent commit
    parent_sha = None
    try:
        ref_data = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/refs/heads/main", token)
        parent_sha = ref_data["object"]["sha"]
    except Exception:
        try:
            ref_data = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/refs/heads/master", token)
            parent_sha = ref_data["object"]["sha"]
        except Exception:
            pass

    commit_msg = f"Release v{version_str}: Zero-Stall Audio, Authentic GH3 Miss Flubs & Stem Muting, USB Guitar Support, Custom Icon"
    commit_payload = {
        "message": commit_msg,
        "tree": tree_sha,
        "parents": [parent_sha] if parent_sha else []
    }
    print("[+] Creating Git commit...")
    commit_res = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/commits", token, data=commit_payload, method="POST")
    commit_sha = commit_res["sha"]

    # Update or create refs/heads/main
    print("[+] Updating 'main' branch reference...")
    if parent_sha:
        api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/refs/heads/main", token, data={"sha": commit_sha, "force": True}, method="PATCH")
    else:
        api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/refs", token, data={"ref": "refs/heads/main", "sha": commit_sha}, method="POST")

    # Create tag
    tag_name = f"v{version_str}"
    print(f"[+] Creating tag '{tag_name}'...")
    try:
        api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/refs", token, data={"ref": f"refs/tags/{tag_name}", "sha": commit_sha}, method="POST")
    except Exception:
        api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/git/refs/tags/{tag_name}", token, data={"sha": commit_sha, "force": True}, method="PATCH")

    return tag_name

def upload_release_pkg(token, root_dir, tag_name):
    # Find PKG candidate
    pkg_candidates = [
        os.path.join(root_dir, f"hero_{tag_name}.pkg"),
        os.path.join(root_dir, "build", f"hero_{tag_name}.pkg"),
        os.path.join(root_dir, "hero.pkg"),
        os.path.join(root_dir, "build", "hero.pkg")
    ]
    found_pkg = None
    for p in pkg_candidates:
        if os.path.exists(p) and os.path.isfile(p):
            found_pkg = p
            break
            
    # Read release notes if available
    notes = f"Clone Hero PS4 Release {tag_name}"
    notes_file = os.path.join(root_dir, f"RELEASE_NOTES_{tag_name}.md")
    if os.path.exists(notes_file):
        try:
            with open(notes_file, "r", encoding="utf-8") as nf:
                notes = nf.read()
        except Exception:
            pass

    print(f"[+] Creating GitHub Release '{tag_name}'...")
    rel_payload = {
        "tag_name": tag_name,
        "name": f"Clone Hero PS4 {tag_name}",
        "body": notes,
        "draft": False,
        "prerelease": False
    }
    
    try:
        rel_res = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/releases", token, data=rel_payload, method="POST")
    except Exception:
        # Get existing release
        rel_res = api_req(f"{API_BASE}/repos/{GITHUB_USER}/{REPO_NAME}/releases/tags/{tag_name}", token)

    if found_pkg:
        pkg_name = os.path.basename(found_pkg)
        pkg_size = os.path.getsize(found_pkg)
        print(f"[+] Found compiled PKG binary: {found_pkg} ({pkg_size / 1024 / 1024:.2f} MB)")
        print(f"[+] Uploading {pkg_name} to GitHub Release assets...")
        
        upload_url = rel_res.get("upload_url", "").split("{")[0]
        if upload_url:
            upload_url = f"{upload_url}?name={pkg_name}"
            with open(found_pkg, "rb") as fp:
                pkg_data = fp.read()
            api_req(
                upload_url,
                token,
                data=pkg_data,
                method="POST",
                headers_extra={"Content-Type": "application/octet-stream"}
            )
            print(f"[+] Successfully attached {pkg_name} to GitHub Release!")
    else:
        print("[*] Note: No .pkg file found to attach. Run ./build_pkg.sh first if you want to attach the binary.")

def main():
    token = prompt_token()
    script_dir = os.path.dirname(os.path.abspath(__file__))
    
    # Read version
    ver = "1.22"
    ver_path = os.path.join(script_dir, ".build_version")
    if os.path.exists(ver_path):
        try:
            with open(ver_path, "r") as fp:
                ver = fp.read().strip()
        except Exception:
            pass

    ensure_repo(token)
    tag_name = upload_tree_and_commit(token, script_dir, ver)
    upload_release_pkg(token, script_dir, tag_name)
    
    print("\n" + "=" * 66)
    print(">>> SUCCESS! Entire Clone Hero PS4 repository uploaded to:")
    print(f"    https://github.com/{GITHUB_USER}/{REPO_NAME}")
    print(f"    Releases: https://github.com/{GITHUB_USER}/{REPO_NAME}/releases/tag/{tag_name}")
    print("=" * 66)

if __name__ == "__main__":
    main()
