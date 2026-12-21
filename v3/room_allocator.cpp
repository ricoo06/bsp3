#include <iostream>
#include "room_allocator.hpp"

namespace bsp3 {


RoomAllocator::RoomAllocator (const std::vector<Request> &requests,
                              const std::vector<Room> &rooms,
                              const std::vector<std::set<RoomId>> &connected_rooms,
                              int days)
{
  for (const Request& request : requests)
    requests_[request.request_id] = request;
    
  for (const Room& room : rooms) {
    /* single keys */
    RoomKey key = { .room_ids = {room.room_id} };
    rooms_[room.room_id] = room;
    rooms_keyed_[key] = room;
    std::cout << std::format("single room {}: cap={}", room.room_id, room.capacity) << std::endl;
  }

  for (const std::set<RoomId> &group : connected_rooms) {
    /*
     * Glorified bitfield
     */
    const std::vector<RoomId> items(group.begin(), group.end());

    for (uint64_t items_included = 1;
         items_included < (1ull << items.size());
         ++items_included) {

      if (std::popcount(items_included) < 2)
        /* don't do single or empty keys */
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

      std::cout << "Keyed room (";
      for (RoomId room_id : key.room_ids)
        std::cout << " " << room_id;
      std::cout << std::format(") cap={}", room.capacity) << std::endl;
      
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

  std::cout << "number of vars: " << var_counter_ << std::endl;

  int slv_res = slv_.solve();
  int rc;

  switch (slv_res) {
    case 10: {
      std::cout << "satisfied" << std::endl;
      rc = 0;
      break;
    }

    case 20: {
      std::cout << "unsatisfied" << std::endl;
      rc = +1;
      break;
    }

    case 30:
    default: {
      std::cout << "unknown" << std::endl;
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
  std::vector<Decision> decisions{};
  
  for (auto it_request_qrd : requests_qrd_) {
    RequestId request_id = it_request_qrd.first;
    const QrdTuple &qrd = it_request_qrd.second;
    const Request &request = requests_.at(request_id);
    Date start_date = qrd.date;
    Date end_date = start_date + request.length_of_stay - 1;

    Decision d = {request_id, qrd.room_key, start_date, end_date};
    decisions.push_back(d);
  }
  
  return decisions;
}


void
RoomAllocator::show_stats()
const
{
  std::cout << "Statistics:" << std::endl;
  std::cout << "  top-level clauses: " << stats_.num_top_clauses << std::endl;
}


void
RoomAllocator::notify_assignment (const std::vector<int> &lits)
{
  for (int l : lits) {
    trail_.push_back(l);

    std::cout << "assigned " << pr_(l) << std::endl;
    
    if (l < 0)
      continue;

    int v = l;

    const QrdTuple &qrd = vars_start_dec_.at(v);
    const RequestId request_id = qrd.request_id;
    const Request &request = requests_.at(request_id);
    const Date start_date = qrd.date;
    const Date end_date = start_date + request.length_of_stay - 1;

    if (qrd.request_id == 2)
      std::cout << "my breakpoint" << std::endl;

    std::cout << std::format("request_id={}; v={}", request_id, v)
      << std::endl;

    /*
     * Partial constraint: "Not more than 1 booking per request"
      */
    if (requests_qrd_.contains(request_id)) {
      prop_lits_.too_many_for_request.push_back(-v);
      const QrdTuple &prev_qrd = requests_qrd_.at(request_id);
      std::cout << std::format("Already got {}: excluding {}", pr_(prev_qrd), pr_(qrd))
        << std::endl;
      const int prev_v = vars_start_enc_.at(prev_qrd);

      prop_reasons_[-v].reasons.push_back({-prev_v, -l});
      goto next_lit;
    }

    /*
     * Partial constraint: "Only 1 booking per day in a given room"
     */
    for (Date date = start_date; date <= end_date; ++date) {
      std::pair<RoomKey, Date> rd = {qrd.room_key, date};
      std::cout << std::format("checking {} against {}... ",
        pr_(qrd), pr_(rd));

      if (room_day_qrd_.contains(rd)) {
        std::cout << "blocked" << std::endl;
        
        prop_lits_.blocked_by_other_booking.push_back(-v);
        const QrdTuple &prev_qrd = room_day_qrd_.at(rd);
        const int prev_v = vars_start_enc_.at(prev_qrd);

        std::cout << std::format("Already booked {}: excluding {}",
          pr_(prev_qrd), pr_(qrd)) << std::endl;
      
        prop_reasons_[-v].reasons.push_back({-prev_v, -l});
        std::cout << std::format("Number of reasons for {}: {}",
          -v, prop_reasons_.at(-v).reasons.size()) << std::endl;
        goto next_lit;
      }

      std::cout << "ok" << std::endl;
    }

    /*
     * Locally valid assignment. Register everything.
     */

    /* Exclude for this request */
    requests_qrd_[request_id] = qrd;

    /* NOTE */
    /* Exclude for other requests */
    std::cout << "Start excluding room-based for " << pr_(qrd) << std::endl;
    for (auto it_keyed_room : rooms_keyed_) {
      const RoomKey &room_key = it_keyed_room.first;

      if (! qrd.room_key.intersects(room_key) ) {
        continue;
      }

      for (Date date = start_date; date <= end_date; ++date) {
        std::pair<RoomKey, Date> excl_rd = {room_key, date};
        std::cout << std::format("  excluded {}", pr_(excl_rd)) << std::endl;
        room_day_qrd_[excl_rd] = qrd;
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

  std::cout << std::format("Backtracking from level {} to {}", old_level, new_level) << std::endl;
  
  if (new_level < old_level) {
    const size_t old_lim = trail_.size();
    const size_t new_lim = level_lims_.at(new_level);

    for (size_t i = 0; i < old_lim - new_lim; ++i) {
      /*
       * Walk the excess trail backwards
       */
      const size_t j = old_lim - i - 1;
      const int lit = trail_.at(j);
      
      if (lit < 0) {
        /*
         * Maybe a literal was queued but not propagated. Unqueue it.
         */
        if (prop_lits_.too_many_for_request.size() > 0
         && prop_lits_.too_many_for_request.back() == lit)
          prop_lits_.too_many_for_request.pop_back();
        else if (prop_lits_.blocked_by_other_booking.size() > 0
              && prop_lits_.blocked_by_other_booking.back() == lit)
          prop_lits_.blocked_by_other_booking.pop_back();

        // prop_reasons_.erase(lit); /* XXX: do we need to erase? */
        continue;
      }


      /*
       * Remove markers
       */
      int v = lit;

      const QrdTuple &qrd = vars_start_dec_.at(lit);
      RequestId request_id = qrd.request_id;
      const RoomKey &room_key = qrd.room_key;
      const Request &request = requests_.at(request_id);

      /*
       *
       */
      if (requests_qrd_.contains(qrd.request_id)
       && requests_qrd_.at(qrd.request_id) != qrd)
        continue;

      requests_qrd_.erase(request_id);

      for (auto it_keyed_room : rooms_keyed_) {
        const RoomKey &excl_room_key = it_keyed_room.first;

        if (! qrd.room_key.intersects(room_key) )
          continue;
        
        Date start_date = qrd.date;
        Date end_date = start_date + request.length_of_stay - 1;

        for (Date date = start_date; date <= end_date; ++date) {
          std::pair<RoomKey, Date> rd = {excl_room_key, date};
          room_day_qrd_.erase(rd);
        }
      }
    }

    trail_.resize(new_lim);
    level_lims_.resize(new_level);
  }
}


bool
RoomAllocator::cb_check_found_model (const std::vector<int> &model)
{
  /* ... */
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
  std::cout << std::format("cb_propagate: {} {}",
    prop_lits_.too_many_for_request.size(),
    prop_lits_.blocked_by_other_booking.size())
    << std::endl;
  
  if (! prop_lits_.too_many_for_request.empty() ) {
    int v = prop_lits_.too_many_for_request.back();
    prop_lits_.too_many_for_request.pop_back();
    return v;
  }

  if (! prop_lits_.blocked_by_other_booking.empty() ) {
    int v = prop_lits_.blocked_by_other_booking.back();
    prop_lits_.blocked_by_other_booking.pop_back();
    return v;
  }

  return 0;
}


int
RoomAllocator::cb_add_reason_clause_lit (int plit)
{
  if (! prop_reason_active_ ) {
    const PropReasons &reasons = prop_reasons_.at(plit);
    const std::pair<int, int> &r = reasons.reasons.at(0);
    /* XXX */

    prop_reason_clause_ = {r.first, r.second};
    prop_reason_idx_ = 0;
    prop_reason_active_ = true;
  }

  if (prop_reason_idx_ < prop_reason_clause_.size())
    return prop_reason_clause_.at(prop_reason_idx_++);

  prop_reason_active_ = false;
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
        new_start_var_(qrd);
      }
    }
  }
}


int
RoomAllocator::new_start_var_ (const QrdTuple &qrd)
{
  int v = ++var_counter_;
  vars_start_enc_[qrd] = v;
  vars_start_dec_[v]   = qrd;
  return 0;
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

  /*
   * O(n^3) masterpiece
   */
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
  }

 
  /* ... */
  
}


std::string
RoomAllocator::pr_ (const QrdTuple &qrd)
const
{
  std::string s{};

  s.append("(");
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
  int v = l < 0 ? -l : l;
  if (v > var_counter_)
    return "(UNKNOWN VAR)";

  std::string pref = l < 0 ? "-" : "+";

  const QrdTuple &qrd = vars_start_dec_.at(v);
  return pref + pr_(qrd);
}


} /* namespace bsp3 */
