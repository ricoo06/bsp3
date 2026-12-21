/*
 * v4
*/

#include <iostream>
#include "room_allocator.hpp"

namespace bsp3 {

/*
 * XXX: validator
 */


RoomAllocator::RoomAllocator (const std::vector<Request> &requests,
                              const std::vector<Room> &rooms,
                              const std::vector<std::set<RoomId>> &connected_rooms,
                              int days)
{
  for (const Request &request : requests)
    requests_[request.request_id] = request;

  for (const Room &room : rooms) {
    RoomKey key = { .room_ids = {room.room_id} };
    rooms_[room.room_id] = room;
    rooms_keyed_[key] = room;
  }

  for (const std::set<RoomId> &group : connected_rooms) {
    const std::vector<RoomId> items(group.begin(), group.end());

    for (uint64_t items_included = 1;
         items_included < (1ull << items.size());
         ++items_included) {

      if (std::popcount(items_included) < 2)
        continue;

      RoomKey key{};
      Room room{};

      for (uint64_t i = 0; i < items.size(); ++i) {
        uint64_t bit = (1ull << i);

        if (items_included & bit) {
          const RoomId single_room_id = items.at(i);
          const Room &single_room = rooms_.at(single_room_id);
          key.room_ids.push_back(single_room_id);
          room.capacity += single_room.capacity;
        }
      }

      rooms_keyed_[key] = std::move(room);
    }
  }

  days_ = days;
}


RoomAllocator::~RoomAllocator ()
{
  if (running_)
    slv_.disconnect_external_propagator();
}


int
RoomAllocator::run ()
{
  running_ = true;

  create_vars_();
  slv_.connect_external_propagator(this);
  observe_vars_();
  encode_();

  int slv_res = slv_.solve();
  int rc;

  switch (slv_res) {
    case 10: {
      /* satisfied */
      rc = 0;
      break;
    }

    case 20: {
      /* unsatisfied */
      rc = +1;
      break;
    }

    case 30:
    default: {
      /* unknown */
      rc = -1;
      break;
    }
  }

  done_ = true;
  return rc;
}


std::vector<Decision>
RoomAllocator::decode ()
{
  /*
   * TODO: Check if valid state
   */
  return decisions_;
}


void
RoomAllocator::show_stats ()
const
{
  debug_show_("Statistics:");
  debug_show_(std::format("  top-level clauses: {}", stats_.num_top_clauses));
}


void
RoomAllocator::notify_assignment (const std::vector<int> &lits)
{
  for (int l : lits) {
    trail_.push_back(l);

    debug_show_(std::format("assigned: {}", pr_(l)));

    if (l < 0) {
      for (auto it_reasons = prop_.reasons.begin();
           it_reasons != prop_.reasons.end(); ) {
        const int p = it_reasons->first;
        const std::pair<int, int> &r = it_reasons->second;

        if (p == l || r.first == l || r.second == l)
          it_reasons = prop_.reasons.erase(it_reasons);
        else
          ++it_reasons;
      }
      
      continue;
    }

    const int v = l;

    const QrdTuple &qrd = vars_start_dec_.at(v);
    const RequestId request_id = qrd.request_id;
    const Request &request = requests_.at(request_id);
    const Date start_date = qrd.date;
    const Date end_date = start_date + request.length_of_stay - 1;


    /*
     * Partial constraint: "No more than 1 booking per request"
     */
    if (requests_qrd_.contains(request_id)) {
      const QrdTuple &reason_qrd = requests_qrd_.at(request_id);
      const int reason_v = vars_start_enc_.at(reason_qrd);
      debug_show_(std::format("Already have a booking for request {} through {}",
        request_id, pr_(reason_qrd)));

      prop_.queued_lits.push(-v);
      prop_.reasons[-v] = { -reason_v, -v }; // reason_v => -v
      goto next_lit;
    }


    /*
     * Partial constraint: "A room can only have up to 1 booking at a given time"
     */
    for (Date date = start_date; date <= end_date; ++date) {
      std::pair<RoomKey, Date> rd = {qrd.room_key, date};

      if (room_day_qrd_sets_.contains(rd)) {
        debug_show_(std::format("Already have booking in {}",
          pr_(rd)));
        const QrdTuple &reason_qrd = room_day_qrd_sets_.at(rd).at(0);
        const int reason_v = vars_start_enc_.at(reason_qrd);

        /* XXX: multiple reasons allowed? */
        prop_.queued_lits.push(-v);
        prop_.reasons[-v] = { -reason_v, -v }; // reason_v => -v
        goto next_lit;
      }
    }


    /*
     * Assignment valid under current trail. Register everything.
     */


    /* Exclude for this request */
    requests_qrd_[request_id] = qrd;

    /* Exclude for other requests. */
    /* NOTE: this is where v3 broke */
    debug_show_(std::format("Start excluding room-based for {}", pr_(qrd)));
    for (auto it_keyed_room : rooms_keyed_) {
      const RoomKey &room_key = it_keyed_room.first;

      if (! qrd.room_key.intersects(room_key) )
        continue;
      
      for (Date date = start_date; date <= end_date; ++date) {
        std::pair<RoomKey, Date> excl_rd = {room_key, date};
        debug_show_(std::format("  excluded {}", pr_(excl_rd)));
        room_day_qrd_sets_[excl_rd].push_back(qrd);
      }
    }
    
next_lit:
  }
}


void
RoomAllocator::notify_new_decision_level ()
{
  level_lims_.push_back(trail_.size());
}


void
RoomAllocator::notify_backtrack (size_t new_level)
{
  const size_t old_level = level_lims_.size();

  if (new_level >= old_level)
    /* shouldn't happen */
    return;

  const size_t old_lim = trail_.size();
  const size_t new_lim = level_lims_.at(new_level);
  
  debug_show_(std::format("Backtracking from level {} ({}) to {} ({})",
    old_level, old_lim, new_level, new_lim));

  for (size_t i = 0; i < old_lim - new_lim; ++i) {
    const size_t j = old_lim - i - 1;
    const int l = trail_.at(j);

    /* Reset reason */
    const int v = l > 0 ? +l : -l;
    prop_.reasons.erase(v);

    if (l < 0)
      continue;

    const QrdTuple &qrd = vars_start_dec_.at(v);
    const RequestId request_id = qrd.request_id;
    const Request &request = requests_.at(request_id);

    /*
     * XXX: what about queued literals?
     */

    /*
     * Remove same-request exclusion marker
     */
    if (requests_qrd_.contains(request_id)
     && requests_qrd_.at(request_id) == qrd) {
      debug_show_(std::format("erased req for {} {}",
        request_id, pr_(qrd)));
      requests_qrd_.erase(request_id);
    }

    /*
     * Remove linked-room exclusion markers
     */
    for (auto it_keyed_room : rooms_keyed_) {
      const RoomKey &excl_room_key = it_keyed_room.first;

      if (! qrd.room_key.intersects(excl_room_key) )
        continue;

      const Date start_date = qrd.date;
      const Date end_date = start_date + request.length_of_stay - 1;

      for (Date date = start_date; date <= end_date; ++date) {
        std::pair<RoomKey, Date> rd = {excl_room_key, date};
        auto it_set = room_day_qrd_sets_.find(rd);

        if (it_set == room_day_qrd_sets_.end())
          continue;

        auto begin = (*it_set).second.begin();
        auto end = (*it_set).second.end();
        auto it_e = std::find(begin, end, qrd);

        if (it_e == end)
          continue;

        (*it_set).second.erase(it_e);

        if ((*it_set).second.size() == 0)
          room_day_qrd_sets_.erase(it_set);
      }
    }
  }

  prop_.queued_lits = std::queue<int>();
  trail_.resize(new_lim);
  level_lims_.resize(new_level);
}


bool
RoomAllocator::cb_check_found_model (const std::vector<int> &model)
{
  /*
   * XXX: No need to explicitly check if the model is valid,
   * since we already do it at every step?
   */

  decisions_ = {};

  for (auto it_req_qrd : requests_qrd_) {
    const RequestId request_id = it_req_qrd.first;
    const QrdTuple &qrd = it_req_qrd.second;
    const Request &request = requests_.at(qrd.request_id);
    
    Decision d;
    d.request_id = request_id;
    d.room_key = qrd.room_key;
    d.start_date = qrd.date;
    d.end_date = d.start_date + request.length_of_stay - 1;

    decisions_.push_back(d);
  }
  
  return true;
}


bool
RoomAllocator::cb_has_external_clause (bool &is_forgettable)
{
  is_forgettable = false;

  if (pending_clauses_.empty())
    return false;

  ext_clause_ = std::move(pending_clauses_.back());
  pending_clauses_.pop_back();
  ext_idx_ = 0;
  return true;
}


int
RoomAllocator::cb_add_external_clause_lit ()
{
  if (ext_idx_ < ext_clause_.size())
    return ext_clause_.at(ext_idx_++);

  return 0;
}


int
RoomAllocator::cb_propagate ()
{
  /* FIXME */

  if (! prop_.queued_lits.empty() ) {
    int l = prop_.queued_lits.front();
    prop_.queued_lits.pop();

    return l;
  }

  return 0;
}


int
RoomAllocator::cb_add_reason_clause_lit (int plit)
{
  if (! prop_.reasons.contains(plit) ) {
    debug_show_(std::format("No reason found for {}", plit));
    return 0;
  }

  if (! prop_.reason_active ) {
    /* XXX: multiple reasons? */
    std::pair<int, int> &r = prop_.reasons.at(plit);

    debug_show_(std::format("loading reason for {}: {} -> {}",
      plit, -r.first, r.second));

    prop_.reason_clause = {r.first, r.second};
    prop_.reason_idx = 0;
    prop_.reason_active = true;
  }

  if (prop_.reason_idx < prop_.reason_clause.size()) {
    int l = prop_.reason_clause.at(prop_.reason_idx++);
    return l;
  }

  prop_.reason_active = false;
  return 0;
}


int
RoomAllocator::cb_decide ()
{
  return 0;
}


void
RoomAllocator::create_vars_ ()
{
  for (auto it_request : requests_) {
    RequestId request_id = it_request.first;
    const Request &request = it_request.second;

    for (auto it_room : rooms_keyed_) {
      const RoomKey &room_key = it_room.first;
      const Room &room = it_room.second;

      if (room.capacity < request.num_people)
        continue;

      for (Date date = 0; date <= days_ - request.length_of_stay; ++date) {
        QrdTuple qrd = {request_id, room_key, date};
        create_start_var_(qrd);
      }
    }
  }
}


void
RoomAllocator::create_start_var_ (const QrdTuple &qrd)
{
  int v = ++var_counter_;
  vars_start_enc_[qrd] = v;
  vars_start_dec_[v]   = qrd;

  ++stats_.num_start_vars;
}


void
RoomAllocator::observe_vars_ ()
{
  for (int v = 1; v <= var_counter_; ++v)
    slv_.add_observed_var(v);
}


void
RoomAllocator::encode_ ()
{
  RequestId cur_request_id = -1;

  for (auto it_request : requests_) {
    RequestId request_id = it_request.first;

    for (auto it_var_start : vars_start_enc_) {
      const QrdTuple &qrd = it_var_start.first;
      const int v = it_var_start.second;

      if (qrd.request_id != request_id)
        continue;

      slv_.add(v);
    }

    slv_.add(0);
    ++stats_.num_top_clauses;
  }

}


std::string
RoomAllocator::pr_ (const QrdTuple &qrd, int v)
const
{
  std::string s{};

  s.append("(");

  if (v == 0)
    v = vars_start_enc_.at(qrd);

  s.append("{");
  s.append(std::to_string(v));
  s.append("}");
  
  s.append(" ");
  s.append(std::to_string(qrd.request_id));
  s.append(" ");
  s.append("[ ");
  for (RoomId room_id : qrd.room_key.room_ids) {
    s.append(std::to_string(room_id));
    s.append(" ");
  }
  s.append("]");
  s.append(" ");
  s.append(std::to_string(qrd.date));
  s.append(")");

  return s;
}


std::string
RoomAllocator::pr_ (const std::pair<RoomKey, Date> &rd)
const
{
  std::string s{};

  s.append("([ ");
  for (RoomId room_id : rd.first.room_ids) {
    s.append(std::to_string(room_id));
    s.append(" ");
  }
  s.append("] ");
  s.append(std::to_string(rd.second));
  s.append(")");

  return s;
}


std::string
RoomAllocator::pr_ (int l)
const
{
  std::string pref = l < 0 ? "-" : "+";
  int v = l < 0  ? -l : l;
  if (v > var_counter_)
    return pref + "( UNKNOWN VARIABLE )";
  const QrdTuple &qrd = vars_start_dec_.at(v);
  return pref + pr_(qrd, v);
}


void
RoomAllocator::debug_show_ (const std::string &s)
const
{
  std::cout << s << std::endl;
}


} /* namespace bsp3 */
