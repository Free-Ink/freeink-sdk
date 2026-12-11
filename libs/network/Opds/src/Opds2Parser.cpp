#include "Opds2Parser.h"

#include <OpdsLog.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace OpdsLimits;

// The JSON tokenizer drops any string longer than its buffer (tokenOverflow
// skips the onString callback), so every field the parser stores must fit
// within the buffer's effective capacity or long values would vanish before
// assignBounded() truncates them. The URL limits are the largest fields.
static_assert(MAX_HREF_CHARS < StreamingJsonParser::TOKEN_BUF_SIZE - 1 &&
                  MAX_SEARCH_TEMPLATE_CHARS < StreamingJsonParser::TOKEN_BUF_SIZE - 1 &&
                  MAX_PAGE_URL_CHARS < StreamingJsonParser::TOKEN_BUF_SIZE - 1,
              "OPDS field limits must fit the JSON token buffer or values are dropped by tokenOverflow");

Opds2Parser::Opds2Parser()
    : parser(JsonCallbacks{this, &sOnKey, &sOnString, &sOnNumber, &sOnBool, nullptr, &sOnObjectStart, &sOnObjectEnd,
                           &sOnArrayStart, &sOnArrayEnd}) {
  entryLimit = reserveFeedEntries(entries);
  if (entryLimit == 0) errorOccured = true;
}

void Opds2Parser::setPreferredLanguage(const char* lang) {
  if (!lang) {
    preferredLang[0] = '\0';
    return;
  }
  size_t i = 0;
  for (; lang[i] && i < sizeof(preferredLang) - 1; ++i) {
    preferredLang[i] = static_cast<char>((lang[i] >= 'A' && lang[i] <= 'Z') ? lang[i] + 32 : lang[i]);
  }
  preferredLang[i] = '\0';
}

// Case-insensitive match of the current localized-title key against the
// preferred language: "en" matches "en" and "en-US" (but not "eng").
bool Opds2Parser::pendingKeyIsPreferred() const {
  if (!preferredLang[0]) return false;
  size_t i = 0;
  for (; preferredLang[i]; ++i) {
    const char k = pendingKey[i];
    const char kl = static_cast<char>((k >= 'A' && k <= 'Z') ? k + 32 : k);
    if (kl != preferredLang[i]) return false;
  }
  return pendingKey[i] == '\0' || pendingKey[i] == '-';
}

size_t Opds2Parser::write(const uint8_t c) { return write(&c, 1); }

size_t Opds2Parser::write(const uint8_t* data, const size_t length) {
  if (errorOccured) return length;
  parser.feed(reinterpret_cast<const char*>(data), length);
  if (parser.hasError()) {
    errorOccured = true;
    LOG_DBG("OPDS2", "JSON parse error");
  }
  return length;
}

void Opds2Parser::flush() {
  // End of input: a body that ends before the root object closes is a
  // truncated feed, not a shorter one — reject it rather than presenting the
  // partial catalog as complete.
  if (!sawRoot || depth != 0) {
    LOG_DBG("OPDS2", "Incomplete JSON document");
    errorOccured = true;
    return;
  }
  // Servers often expose the same categories twice: a bare top-level
  // `navigation` list plus `groups` that showcase each category with preview
  // publications. Drop a top-level navigation entry when a group covers it
  // (its title matches a group heading, or its href matches a group's "see
  // all" self link). Unrelated navigation stays, but moves below the groups:
  // the richer preview sections lead the screen.
  if (!sawGroups || topNavIndices.empty()) return;
  std::vector<OpdsEntry> keptNav;
  keptNav.reserve(topNavIndices.size());
  for (const uint16_t index : topNavIndices) {
    const OpdsEntry& nav = entries[index];
    if (!groupCoversNav(nav.title, nav.href)) keptNav.push_back(nav);
  }
  for (auto it = topNavIndices.rbegin(); it != topNavIndices.rend(); ++it) {
    entries.erase(entries.begin() + *it);
  }
  for (auto& nav : keptNav) {
    entries.push_back(std::move(nav));
  }
  topNavIndices.clear();
}

bool Opds2Parser::error() const { return errorOccured || parser.hasError(); }

void Opds2Parser::assignBounded(std::string& target, const char* value, const size_t len, const size_t maxLen) {
  target.assign(value, len < maxLen ? len : maxLen);
}

void Opds2Parser::resetLink() {
  link.href.clear();
  link.title.clear();
  link.relSearch = link.relNext = link.relPrev = link.relFirst = link.relLast = link.relSelf = false;
  link.relShelf = link.relWishlist = link.relHistory = false;
  link.acqRank = -1;
  link.typeEpub = false;
  link.typeIndirect = false;
  link.typePubDoc = false;
  link.typeLcp = false;
  link.templated = false;
  link.numberOfItems = -1;
  link.priceValue.clear();
  link.priceCurrency.clear();
}

void Opds2Parser::applyRel(const char* rel) {
  if (strcmp(rel, "search") == 0) link.relSearch = true;
  if (strcmp(rel, "next") == 0) link.relNext = true;
  if (strcmp(rel, "previous") == 0 || strcmp(rel, "prev") == 0) link.relPrev = true;
  if (strcmp(rel, "first") == 0) link.relFirst = true;
  if (strcmp(rel, "last") == 0) link.relLast = true;
  if (strcmp(rel, "self") == 0) link.relSelf = true;
  if (strstr(rel, "opds-spec.org/shelf") != nullptr) link.relShelf = true;
  if (strstr(rel, "opds-spec.org/wishlist") != nullptr) link.relWishlist = true;
  if (strstr(rel, "opds-spec.org/history") != nullptr) link.relHistory = true;
  const int rank = opdsAcquisitionRank(rel);
  if (rank > link.acqRank) link.acqRank = rank;
}

// ---- scope machine ----

Opds2Parser::Scope Opds2Parser::scopeForChild(const Scope parent, const bool isObject) const {
  switch (parent) {
    case Scope::FEED:
      if (isObject && strcmp(pendingKey, "metadata") == 0) return Scope::FEED_META;
      if (!isObject) {
        if (strcmp(pendingKey, "links") == 0) return Scope::FEED_LINKS;
        if (strcmp(pendingKey, "navigation") == 0) return Scope::NAV;
        if (strcmp(pendingKey, "publications") == 0) return Scope::PUBS;
        if (strcmp(pendingKey, "groups") == 0) return Scope::GROUPS;
        if (strcmp(pendingKey, "facets") == 0) return Scope::FACETS;
      }
      return Scope::SKIP;
    case Scope::FEED_META:
      if (isObject && strcmp(pendingKey, "title") == 0) return Scope::FEED_TITLE;
      return Scope::SKIP;
    case Scope::GROUP:
      if (isObject && strcmp(pendingKey, "metadata") == 0) return Scope::GROUP_META;
      if (!isObject) {
        if (strcmp(pendingKey, "links") == 0) return Scope::GROUP_LINKS;
        if (strcmp(pendingKey, "navigation") == 0) return Scope::NAV;
        if (strcmp(pendingKey, "publications") == 0) return Scope::PUBS;
      }
      return Scope::SKIP;
    case Scope::FEED_LINKS:
      return isObject ? Scope::FEED_LINK : Scope::SKIP;
    case Scope::GROUP_LINKS:
      return isObject ? Scope::GROUP_LINK : Scope::SKIP;
    case Scope::FEED_LINK:
    case Scope::GROUP_LINK:
      if (!isObject && strcmp(pendingKey, "rel") == 0) return Scope::LINK_REL;
      return Scope::SKIP;  // properties, alternate, children
    case Scope::PUB_LINK:
      if (!isObject && strcmp(pendingKey, "rel") == 0) return Scope::LINK_REL;
      if (isObject && strcmp(pendingKey, "properties") == 0) return Scope::PUB_LINK_PROPS;
      return Scope::SKIP;
    case Scope::PUB_LINK_PROPS:
      if (isObject && strcmp(pendingKey, "price") == 0) return Scope::PRICE;
      return Scope::SKIP;  // indirectAcquisition, availability
    case Scope::FACET_LINK:
      if (!isObject && strcmp(pendingKey, "rel") == 0) return Scope::LINK_REL;
      if (isObject && strcmp(pendingKey, "properties") == 0) return Scope::FACET_PROPS;
      return Scope::SKIP;
    case Scope::NAV:
      return isObject ? Scope::NAV_LINK : Scope::SKIP;
    case Scope::PUBS:
      return isObject ? Scope::PUB : Scope::SKIP;
    case Scope::PUB:
      if (isObject && strcmp(pendingKey, "metadata") == 0) return Scope::PUB_META;
      if (!isObject && strcmp(pendingKey, "links") == 0) return Scope::PUB_LINKS;
      if (!isObject && strcmp(pendingKey, "images") == 0) return Scope::PUB_IMAGES;
      return Scope::SKIP;  // reading order, resources
    case Scope::PUB_META:
      if (strcmp(pendingKey, "author") == 0) return isObject ? Scope::AUTHOR : Scope::AUTHOR_ARR;
      if (isObject && strcmp(pendingKey, "title") == 0) return Scope::PUB_TITLE;
      return Scope::SKIP;  // belongsTo, subject, other contributors
    case Scope::AUTHOR_ARR:
      return isObject ? Scope::AUTHOR : Scope::SKIP;
    case Scope::PUB_LINKS:
      return isObject ? Scope::PUB_LINK : Scope::SKIP;
    case Scope::PUB_IMAGES:
      return isObject ? Scope::PUB_IMAGE : Scope::SKIP;
    case Scope::GROUPS:
      return isObject ? Scope::GROUP : Scope::SKIP;
    case Scope::FACETS:
      return isObject ? Scope::FACET : Scope::SKIP;
    case Scope::FACET:
      if (isObject && strcmp(pendingKey, "metadata") == 0) return Scope::FACET_META;
      if (!isObject && strcmp(pendingKey, "links") == 0) return Scope::FACET_LINKS;
      return Scope::SKIP;
    case Scope::FACET_LINKS:
      return isObject ? Scope::FACET_LINK : Scope::SKIP;
    default:
      return Scope::SKIP;
  }
}

void Opds2Parser::beginGroup() {
  sawGroups = true;
  groupTitle.clear();
  groupSelfHref.clear();
  groupStartIndex = entries.size();
  groupPubCount = 0;
}

void Opds2Parser::endGroup() {
  // Field order in the group object is not guaranteed, so the heading and the
  // "see all" entry are applied only once the whole group has been read.
  if (!groupSelfHref.empty()) {
    if (entries.size() < entryLimit) {
      OpdsEntry seeAll;
      seeAll.type = OpdsEntryType::NAVIGATION;
      seeAll.id = OPDS_SEE_ALL_ID;
      seeAll.href = std::move(groupSelfHref);
      entries.push_back(std::move(seeAll));
    } else {
      ++omittedEntryCount;
    }
  }
  if (!groupTitle.empty() && entries.size() > groupStartIndex) {
    entries[groupStartIndex].heading = std::move(groupTitle);
  }
  groupTitle.clear();
  groupSelfHref.clear();
}

void Opds2Parser::onContainerStart(const bool isObject) {
  if (depth >= MAX_DEPTH) {
    errorOccured = true;
    return;
  }
  Scope next;
  if (!sawRoot) {
    sawRoot = true;
    next = isObject ? Scope::FEED : Scope::SKIP;
  } else {
    next = scopeForChild(current(), isObject);
  }
  switch (next) {
    case Scope::FEED_LINK:
    case Scope::NAV_LINK:
    case Scope::PUB_LINK:
    case Scope::GROUP_LINK:
    case Scope::FACET_LINK:
      resetLink();
      break;
    case Scope::PUB:
      currentEntry = OpdsEntry{};
      pubAcqRank = -1;
      pubHasPlainEpub = false;
      break;
    case Scope::GROUP:
      beginGroup();
      break;
    case Scope::FACET:
      facetTitle.clear();
      facetStartIndex = facetEntries.size();
      break;
    case Scope::FEED_TITLE:
    case Scope::PUB_TITLE:
      localizedTitleLocked = false;  // new localized title object; re-arm preference
      break;
    default:
      break;
  }
  stack[depth++] = next;
  pendingKey[0] = '\0';
}

void Opds2Parser::onContainerEnd() {
  if (depth == 0) return;
  const Scope closed = stack[--depth];
  pendingKey[0] = '\0';
  switch (closed) {
    case Scope::FEED_LINK:
      commitFeedLink();
      break;
    case Scope::NAV_LINK:
      commitNavLink();
      break;
    case Scope::PUB_LINK:
      commitPubLink();
      break;
    case Scope::GROUP_LINK:
      commitGroupLink();
      break;
    case Scope::FACET_LINK:
      commitFacetLink();
      break;
    case Scope::PUB:
      commitPublication();
      break;
    case Scope::GROUP:
      endGroup();
      break;
    case Scope::FACET:
      if (!facetTitle.empty() && facetEntries.size() > facetStartIndex) {
        facetEntries[facetStartIndex].heading = std::move(facetTitle);
      }
      facetTitle.clear();
      break;
    default:
      break;
  }
}

void Opds2Parser::onStringValue(const char* value, const size_t len) {
  switch (current()) {
    case Scope::FEED_LINK:
    case Scope::NAV_LINK:
    case Scope::PUB_LINK:
    case Scope::GROUP_LINK:
    case Scope::FACET_LINK:
      if (strcmp(pendingKey, "href") == 0) {
        assignBounded(link.href, value, len, MAX_HREF_CHARS);
      } else if (strcmp(pendingKey, "title") == 0) {
        assignBounded(link.title, value, len, MAX_TITLE_CHARS);
      } else if (strcmp(pendingKey, "rel") == 0) {
        applyRel(value);
      } else if (strcmp(pendingKey, "type") == 0) {
        if (strcmp(value, "application/epub+zip") == 0) link.typeEpub = true;
        if (strcmp(value, "application/opds-publication+json") == 0) {
          link.typeIndirect = true;
          link.typePubDoc = true;
        }
        if (strcmp(value, "application/vnd.readium.lcp.license.v1.0+json") == 0) link.typeLcp = true;
      }
      break;
    case Scope::LINK_REL:
      applyRel(value);
      break;
    case Scope::FEED_META:
      if (strcmp(pendingKey, "title") == 0) assignBounded(feedTitle, value, len, MAX_TITLE_CHARS);
      break;
    case Scope::FEED_TITLE:
      // Localized feed title object: prefer the UI language's translation,
      // otherwise keep the first one seen.
      if (pendingKeyIsPreferred()) {
        assignBounded(feedTitle, value, len, MAX_TITLE_CHARS);
        localizedTitleLocked = true;
      } else if (!localizedTitleLocked && feedTitle.empty()) {
        assignBounded(feedTitle, value, len, MAX_TITLE_CHARS);
      }
      break;
    case Scope::GROUP_META:
      if (strcmp(pendingKey, "title") == 0) assignBounded(groupTitle, value, len, MAX_TITLE_CHARS);
      break;
    case Scope::FACET_META:
      if (strcmp(pendingKey, "title") == 0) assignBounded(facetTitle, value, len, MAX_TITLE_CHARS);
      break;
    case Scope::PUB_META:
      if (strcmp(pendingKey, "title") == 0) {
        assignBounded(currentEntry.title, value, len, MAX_TITLE_CHARS);
      } else if (strcmp(pendingKey, "author") == 0) {
        if (currentEntry.author.empty()) assignBounded(currentEntry.author, value, len, MAX_AUTHOR_CHARS);
      } else if (strcmp(pendingKey, "identifier") == 0) {
        assignBounded(currentEntry.id, value, len, MAX_ID_CHARS);
      } else if (strcmp(pendingKey, "description") == 0) {
        // Inline feed description: the detail page's source when the
        // publication offers no self document (or that document omits it).
        assignBounded(currentEntry.description, value, len, MAX_DESCRIPTION_CHARS);
      }
      break;
    case Scope::PUB_TITLE:
      // Localized title object: prefer the UI language's translation, otherwise
      // keep the first one seen.
      if (pendingKeyIsPreferred()) {
        assignBounded(currentEntry.title, value, len, MAX_TITLE_CHARS);
        localizedTitleLocked = true;
      } else if (!localizedTitleLocked && currentEntry.title.empty()) {
        assignBounded(currentEntry.title, value, len, MAX_TITLE_CHARS);
      }
      break;
    case Scope::AUTHOR:
      if (strcmp(pendingKey, "name") == 0 && currentEntry.author.empty()) {
        assignBounded(currentEntry.author, value, len, MAX_AUTHOR_CHARS);
      }
      break;
    case Scope::AUTHOR_ARR:
      // Array of contributor name strings: take the first.
      if (currentEntry.author.empty()) assignBounded(currentEntry.author, value, len, MAX_AUTHOR_CHARS);
      break;
    case Scope::PUB_IMAGE:
      // First image entry is the cover, matching the publication-doc parser.
      if (strcmp(pendingKey, "href") == 0 && currentEntry.coverHref.empty()) {
        assignBounded(currentEntry.coverHref, value, len, MAX_HREF_CHARS);
      }
      break;
    case Scope::PRICE:
      if (strcmp(pendingKey, "currency") == 0) assignBounded(link.priceCurrency, value, len, 8);
      break;
    default:
      break;
  }
}

void Opds2Parser::onNumberValue(const char* value) {
  switch (current()) {
    case Scope::FEED_META:
      if (strcmp(pendingKey, "numberOfItems") == 0) {
        feedNumberOfItems = static_cast<int32_t>(strtol(value, nullptr, 10));
      } else if (strcmp(pendingKey, "itemsPerPage") == 0) {
        feedItemsPerPage = static_cast<int32_t>(strtol(value, nullptr, 10));
      } else if (strcmp(pendingKey, "currentPage") == 0) {
        feedCurrentPage = static_cast<int32_t>(strtol(value, nullptr, 10));
      }
      break;
    case Scope::FACET_PROPS:
      if (strcmp(pendingKey, "numberOfItems") == 0) {
        link.numberOfItems = static_cast<int32_t>(strtol(value, nullptr, 10));
      }
      break;
    case Scope::PRICE:
      if (strcmp(pendingKey, "value") == 0) link.priceValue.assign(value, strnlen(value, 16));
      break;
    default:
      break;
  }
}

// ---- commits ----

void Opds2Parser::commitFeedLink() {
  if (link.href.empty()) return;
  if (link.relSearch && (link.templated || link.href.find('{') != std::string::npos)) {
    if (searchTemplate.empty() && link.href.size() <= MAX_SEARCH_TEMPLATE_CHARS) searchTemplate = link.href;
    return;
  }
  if (link.relNext && nextPageUrl.empty()) nextPageUrl = link.href;
  if (link.relPrev && prevPageUrl.empty()) prevPageUrl = link.href;
  if (link.relFirst && firstPageUrl.empty()) firstPageUrl = link.href;
  if (link.relLast && lastPageUrl.empty()) lastPageUrl = link.href;
  if (link.relShelf && shelfUrl.empty()) shelfUrl = link.href;
  if (link.relWishlist && wishlistUrl.empty()) wishlistUrl = link.href;
  if (link.relHistory && historyUrl.empty()) historyUrl = link.href;
}

bool Opds2Parser::groupCoversNav(const std::string& title, const std::string& href) const {
  for (const auto& entry : entries) {
    if ((!entry.heading.empty() && entry.heading == title) || (entry.id == OPDS_SEE_ALL_ID && entry.href == href)) {
      return true;
    }
  }
  return false;
}

void Opds2Parser::commitNavLink() {
  if (link.href.empty() || link.title.empty()) return;
  // A dropped top-level link could have been deduplicated against a group.
  const bool topLevel = depth >= 2 && stack[depth - 2] == Scope::FEED;
  if (topLevel) sawTopNav = true;
  if (entries.size() >= entryLimit) {
    if (!(topLevel && sawGroups && groupCoversNav(link.title, link.href))) ++omittedEntryCount;
    return;
  }
  // The stack still holds ... FEED/GROUP > NAV at this point (NAV_LINK was
  // just popped); only top-level navigation participates in group dedup.
  if (topLevel) {
    topNavIndices.push_back(static_cast<uint16_t>(entries.size()));
  }
  OpdsEntry entry;
  entry.type = OpdsEntryType::NAVIGATION;
  entry.title = std::move(link.title);
  entry.href = std::move(link.href);
  entries.push_back(std::move(entry));
}

void Opds2Parser::commitGroupLink() {
  if (link.relSelf && groupSelfHref.empty()) groupSelfHref = std::move(link.href);
}

void Opds2Parser::commitFacetLink() {
  if (link.href.empty() || link.title.empty()) return;
  if (facetEntries.capacity() == 0) reserveFacetEntries(facetEntries);
  if (facetEntries.size() >= facetEntries.capacity()) {
    facetsTruncated = true;
    return;
  }
  OpdsEntry entry;
  entry.type = OpdsEntryType::NAVIGATION;
  entry.title = std::move(link.title);
  entry.href = std::move(link.href);
  if (link.numberOfItems >= 0) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%ld", static_cast<long>(link.numberOfItems));
    entry.detail = buf;
  }
  facetEntries.push_back(std::move(entry));
}

void Opds2Parser::commitPubLink() {
  // A rel="self" publication document is the detail-page source, not an
  // acquisition.
  if (link.relSelf && link.typePubDoc && !link.href.empty() && currentEntry.selfHref.empty()) {
    currentEntry.selfHref = link.href;
    return;
  }
  if (link.href.empty() || link.acqRank < 0) return;

  // A buy/acquisition link may point at an HTML checkout page (shops like
  // Readino nest the real format in properties.indirectAcquisition), which the
  // reader can't download directly. Still record the purchase + price so the
  // book lists and opens its detail page; a real EPUB/indirect link, if any,
  // supplies the download href below.
  if (!(link.typeEpub || link.typeIndirect || link.typeLcp)) {
    if (link.acqRank == 0 && !currentEntry.purchase) {
      currentEntry.purchase = true;
      if (currentEntry.detail.empty() && !link.priceValue.empty()) {
        currentEntry.detail = link.priceValue;
        if (!link.priceCurrency.empty()) {
          currentEntry.detail += ' ';
          currentEntry.detail += link.priceCurrency;
        }
      }
    }
    return;
  }

  const bool isPlainEpub =
      link.typeEpub && (link.href.find(".epub") != std::string::npos || link.href.find("/epub/") != std::string::npos);

  // Preference order: higher acquisition rank (open-access > acquisition >
  // borrow > buy); at equal rank a direct EPUB beats an indirect link; among
  // direct EPUBs a plain .epub path beats a derived format (kepub etc.).
  bool better = currentEntry.href.empty() || link.acqRank > pubAcqRank;
  if (!better && link.acqRank == pubAcqRank) {
    if (link.typeEpub && (currentEntry.indirect || currentEntry.lcpLicense)) {
      better = true;  // a direct EPUB beats both an indirect hop and an LCP license
    } else if (link.typeEpub && !currentEntry.indirect && isPlainEpub && !pubHasPlainEpub) {
      better = true;
    } else if (link.typeLcp && currentEntry.indirect && !currentEntry.lcpLicense) {
      better = true;  // a fulfillable LCP license beats an opaque indirect hop
    }
  }
  if (!better) return;

  currentEntry.href = std::move(link.href);
  currentEntry.lcpLicense = link.typeLcp;
  currentEntry.indirect = !link.typeEpub && !link.typeLcp;
  pubAcqRank = link.acqRank;
  pubHasPlainEpub = isPlainEpub;
  currentEntry.purchase = link.acqRank == 0;
  currentEntry.detail.clear();
  if (currentEntry.purchase && !link.priceValue.empty()) {
    currentEntry.detail = link.priceValue;
    if (!link.priceCurrency.empty()) {
      currentEntry.detail += ' ';
      currentEntry.detail += link.priceCurrency;
    }
  }
}
void Opds2Parser::commitPublication() {
  // A publication is listable if it has a title and either a download href or a
  // self (detail-page) link. Shop entries often carry only a self link plus a
  // non-downloadable buy link; they still browse to their detail page.
  if (currentEntry.title.empty() || (currentEntry.href.empty() && currentEntry.selfHref.empty())) return;
  // Grouped publications (stack ... GROUP > PUBS > [PUB just popped]) are a
  // preview: keep only the first MAX_GROUP_PREVIEW so a large group doesn't
  // starve the rest. Top-level (flat-feed) publications are not capped.
  if (depth >= 2 && stack[depth - 2] == Scope::GROUP && ++groupPubCount > MAX_GROUP_PREVIEW) return;
  if (entries.size() >= entryLimit) {
    ++omittedEntryCount;
    return;
  }
  currentEntry.type = OpdsEntryType::BOOK;
  entries.push_back(std::move(currentEntry));
  currentEntry = OpdsEntry{};
}

// ---- static callbacks ----

void Opds2Parser::sOnKey(void* ctx, const char* key, size_t len) {
  auto* self = static_cast<Opds2Parser*>(ctx);
  const size_t max = sizeof(self->pendingKey) - 1;
  if (len > max) len = max;
  memcpy(self->pendingKey, key, len);
  self->pendingKey[len] = '\0';
}

void Opds2Parser::sOnString(void* ctx, const char* value, const size_t len) {
  static_cast<Opds2Parser*>(ctx)->onStringValue(value, len);
}

void Opds2Parser::sOnNumber(void* ctx, const char* value, size_t) {
  static_cast<Opds2Parser*>(ctx)->onNumberValue(value);
}

void Opds2Parser::sOnBool(void* ctx, const bool value) {
  auto* self = static_cast<Opds2Parser*>(ctx);
  const Scope scope = self->current();
  if ((scope == Scope::FEED_LINK || scope == Scope::PUB_LINK) && strcmp(self->pendingKey, "templated") == 0) {
    self->link.templated = value;
  }
}

void Opds2Parser::sOnObjectStart(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerStart(true); }
void Opds2Parser::sOnObjectEnd(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerEnd(); }
void Opds2Parser::sOnArrayStart(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerStart(false); }
void Opds2Parser::sOnArrayEnd(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerEnd(); }
