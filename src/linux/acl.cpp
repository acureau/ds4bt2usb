// ACL-based device node hiding. Applies a deny ACE for the desktop user via
// libacl; falls back to chmod if libacl is not available.
#include "linux/acl.hpp"

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include "app/logging.hpp"

#ifdef DS4BT2USB_HAVE_ACL
#include <acl/libacl.h>
#include <sys/acl.h>
#endif

namespace linux {

static mode_t get_mode(const std::filesystem::path& path) {
  struct stat st{};
  if (::stat(path.c_str(), &st) < 0)
    throw std::system_error(errno, std::generic_category(),
                            "stat(" + path.string() + ")");
  return st.st_mode;
}

#ifdef DS4BT2USB_HAVE_ACL

static uid_t uid_for_user(const std::string& username) {
  long buf_size = ::sysconf(_SC_GETPW_R_SIZE_MAX);
  if (buf_size < 0) buf_size = 16 * 1024;

  std::vector<char> buffer(static_cast<std::size_t>(buf_size));
  struct passwd pwd{};
  struct passwd* result = nullptr;
  const int rc = ::getpwnam_r(username.c_str(), &pwd, buffer.data(),
                              buffer.size(), &result);
  if (rc != 0)
    throw std::system_error(rc, std::generic_category(),
                            "getpwnam_r(" + username + ")");
  if (!result) throw std::runtime_error("user not found: " + username);
  return pwd.pw_uid;
}

static std::string acl_to_string(acl_t acl) {
  ssize_t len = 0;
  char* text = acl_to_text(acl, &len);
  if (!text)
    throw std::system_error(errno, std::generic_category(), "acl_to_text");

  std::string out{text, static_cast<std::size_t>(len)};
  acl_free(text);
  return out;
}

static acl_entry_t find_or_create_user_entry(acl_t& acl, uid_t uid) {
  acl_entry_t entry{};
  int rc = acl_get_entry(acl, ACL_FIRST_ENTRY, &entry);
  while (rc == 1) {
    acl_tag_t tag{};
    if (acl_get_tag_type(entry, &tag) < 0)
      throw std::system_error(errno, std::generic_category(),
                              "acl_get_tag_type");
    if (tag == ACL_USER) {
      void* qualifier = acl_get_qualifier(entry);
      if (!qualifier)
        throw std::system_error(errno, std::generic_category(),
                                "acl_get_qualifier");
      const uid_t entry_uid = *static_cast<uid_t*>(qualifier);
      acl_free(qualifier);
      if (entry_uid == uid) return entry;
    }
    rc = acl_get_entry(acl, ACL_NEXT_ENTRY, &entry);
  }
  if (rc < 0)
    throw std::system_error(errno, std::generic_category(), "acl_get_entry");

  if (acl_create_entry(&acl, &entry) < 0)
    throw std::system_error(errno, std::generic_category(), "acl_create_entry");
  if (acl_set_tag_type(entry, ACL_USER) < 0)
    throw std::system_error(errno, std::generic_category(), "acl_set_tag_type");
  if (acl_set_qualifier(entry, &uid) < 0)
    throw std::system_error(errno, std::generic_category(),
                            "acl_set_qualifier");
  return entry;
}

static void set_no_permissions(acl_entry_t entry) {
  acl_permset_t perms{};
  if (acl_get_permset(entry, &perms) < 0)
    throw std::system_error(errno, std::generic_category(), "acl_get_permset");
  if (acl_clear_perms(perms) < 0)
    throw std::system_error(errno, std::generic_category(), "acl_clear_perms");
  if (acl_set_permset(entry, perms) < 0)
    throw std::system_error(errno, std::generic_category(), "acl_set_permset");
}

#endif

HiddenDeviceNode HiddenDeviceNode::deny_user(const std::filesystem::path& path,
                                             const std::string& username) {
  HiddenDeviceNode node;
  node.path_ = path;
  node.saved_mode_ = get_mode(path);

#ifdef DS4BT2USB_HAVE_ACL
  const uid_t uid = uid_for_user(username);

  acl_t new_acl = acl_get_file(path.c_str(), ACL_TYPE_ACCESS);
  if (!new_acl)
    throw std::system_error(errno, std::generic_category(),
                            "acl_get_file(" + path.string() + ")");
  node.saved_acl_text_ = acl_to_string(new_acl);

  try {
    acl_entry_t user_entry = find_or_create_user_entry(new_acl, uid);
    set_no_permissions(user_entry);

    // A named user entry requires a valid mask entry. Some input nodes have
    // only the minimal owner/group/other ACL, so text-appending user:...:---
    // can create an ACL the kernel rejects with EINVAL.
    if (acl_calc_mask(&new_acl) < 0)
      throw std::system_error(errno, std::generic_category(), "acl_calc_mask");
    if (acl_valid(new_acl) < 0)
      throw std::system_error(errno, std::generic_category(), "acl_valid");

    if (acl_set_file(path.c_str(), ACL_TYPE_ACCESS, new_acl) < 0) {
      throw std::system_error(errno, std::generic_category(),
                              "acl_set_file(" + path.string() + ")");
    }
    LOG_DEBUG(std::format("ACL deny applied: path={} user={} uid={}",
                          path.string(), username, uid));
  } catch (...) {
    acl_free(new_acl);
    throw;
  }
  acl_free(new_acl);
#else
  // Fallback: remove group and other read bits.
  mode_t new_mode = node.saved_mode_ &
                    ~static_cast<mode_t>(S_IRGRP | S_IWGRP | S_IROTH | S_IWOTH);
  if (::chmod(path.c_str(), new_mode) < 0)
    throw std::system_error(errno, std::generic_category(),
                            "chmod(" + path.string() + ")");
  (void)username;
#endif

  node.active_ = true;
  return node;
}

void HiddenDeviceNode::restore() noexcept {
  if (!active_) return;
  active_ = false;

#ifdef DS4BT2USB_HAVE_ACL
  if (!saved_acl_text_.empty()) {
    acl_t old_acl = acl_from_text(saved_acl_text_.c_str());
    if (old_acl) {
      acl_set_file(path_.c_str(), ACL_TYPE_ACCESS, old_acl);
      acl_free(old_acl);
    }
  }
#else
  ::chmod(path_.c_str(), saved_mode_);
#endif
}

HiddenDeviceNode::~HiddenDeviceNode() noexcept { restore(); }

HiddenDeviceNode::HiddenDeviceNode(HiddenDeviceNode&& other) noexcept
    : path_(std::move(other.path_)),
      saved_acl_text_(std::move(other.saved_acl_text_)),
      saved_mode_(other.saved_mode_),
      active_(std::exchange(other.active_, false)) {}

HiddenDeviceNode& HiddenDeviceNode::operator=(
    HiddenDeviceNode&& other) noexcept {
  if (this != &other) {
    restore();
    path_ = std::move(other.path_);
    saved_acl_text_ = std::move(other.saved_acl_text_);
    saved_mode_ = other.saved_mode_;
    active_ = std::exchange(other.active_, false);
  }
  return *this;
}

std::vector<HiddenDeviceNode> hide_device_nodes(
    const std::vector<std::filesystem::path>& paths,
    const std::string& username) {
  std::vector<HiddenDeviceNode> result;
  result.reserve(paths.size());
  for (const auto& p : paths)
    result.push_back(HiddenDeviceNode::deny_user(p, username));
  return result;
}

}  // namespace linux
