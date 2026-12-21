#include "room_allocator.hpp"
#include <iostream>
#include <format>


using namespace bsp3;
// using RoomAllocator::QrTuple;
// using RoomAllocator::QrdTuple;


RoomAllocator::RoomAllocator (const std::vector<Room> &rooms,
                              const std::vector<Request> &requests,
                              int days)
{
  for (const Room &r : rooms)
    rooms_[r.room_id] = r;

  for (const Request &r : requests)
    requests_[r.request_id] = r;

  days_ = days;
}


RoomAllocator::~RoomAllocator ()
{
  slv_.disconnect_external_propagator();
}


int
RoomAllocator::run ()
{
  register_start_();
  slv_.connect_external_propagator(this);
  flush_observed_();

  done_ = false;
  running_ = true;
  
  int ret;
  int rc = slv_.solve();

  switch (rc) {
    case 10:
      /* satisfiable */
      ret = 0;
      success_ = true;
      break;
    case 20:
      /* unsatisfiable */
      ret = -1;
      break;
    default:
      /* ??? */
      ret = +1;
      break;
  }

  running_ = false;
  done_ = true;
  return ret;
}


std::vector<Decision>
RoomAllocator::decode ()
{
  /* XXX: assert SATISFIED */
  std::cout << "total vars: " << var_counter_ << std::endl;

  std::vector<Decision> decisions;

  for (auto it_request : requests_) {
    RequestId request_id = it_request.first;
    const Request &request = it_request.second;

    for (auto it_room : rooms_) {
      RoomId room_id = it_room.first;
      const Room &room = it_room.second;

      if (room.capacity < request.num_people)
        continue;

      QrTuple qr = {request_id, room_id};
      int qrv = vars_top_enc_.at(qr);

      if (slv_.val(qrv) <= 0)
        /* not this room */
        continue;

      for (Date date = 0; date < days_; ++date) {
        QrdTuple qrd = {request_id, room_id, date};
        int v;

        if (!vars_start_enc_.contains(qrd)
         || slv_.val((v = vars_start_enc_.at(qrd))) <= 0)
          continue;

        Date end_date = date + request.length_of_stay - 1;
        Decision d = {request_id, room_id, date, end_date};
        decisions.push_back(std::move(d));
        break;
      }
    }
  }
  
  return decisions;
}



void
RoomAllocator::notify_assignment (const std::vector<int> &lits)
{
  for (int lit : lits) {
    std::cout << std::format("assigned literal: {} (trail size {})",
      pr_(lit), trail_.size()) << std::endl;
    // std::cout << "assigned " << lit << std::endl;
    trail_.push_back(lit);

    if (vars_top_dec_.contains(lit)) {
      std::cout << "true top: " << pr_(lit) << std::endl;
      true_top_.insert(lit);
      QrTuple qr = vars_top_dec_.at(lit);

      notify_marker_(qr.request_id, qr.room_id);
      continue;
    }
    
    if (vars_norm_dec_.contains(lit)) {
      std::cout << "true norm: " << pr_(lit) << std::endl;
      true_norm_.insert(lit);
      QrdTuple qrd = vars_norm_dec_.at(lit);
      
      RequestMarker &marker =
        notify_marker_(qrd.request_id, qrd.room_id);
      const Request &request = requests_.at(qrd.request_id);
      add_dates_to_marker_(marker, qrd.date, request.length_of_stay);
      continue;
    }

    if (vars_start_dec_.contains(lit)) {
      std::cout << "true start: " << pr_(lit) << std::endl;
      true_start_.insert(lit);
      QrdTuple qrd = vars_start_dec_.at(lit);

      RequestMarker &marker =
        notify_marker_(qrd.request_id, qrd.room_id);
      const Request &request = requests_.at(qrd.request_id);
      add_dates_to_marker_(marker, qrd.date, request.length_of_stay);
      continue;
    }
  }

  flush_observed_();
}


void
RoomAllocator::notify_new_decision_level ()
{
  size_t size = trail_.size();
  std::cout << "new decision level: " << size << std::endl;
  level_lims_.push_back(size);
}


void
RoomAllocator::notify_backtrack (size_t new_level)
{
  std::cout << "backtracking down to " << new_level << std::endl;

  size_t old_level = level_lims_.size();
  
  if (new_level < old_level) {
    for (ssize_t i = (ssize_t)old_level - 1; i >= (ssize_t)new_level; --i) {
      int v = trail_.at(i);

      if (v < 0
       && vars_top_dec_.contains(-v))
        /* propagated from other room */
        continue;

      if (v > 0
       && vars_top_dec_.contains(v)) {
        /* XXX */
        continue;
      }

      if (v < 0
       && vars_norm_dec_.contains(-v))
        continue;

      if (v > 0
       && vars_norm_dec_.contains(v))
        continue;

      if (v < 0
       && vars_start_dec_.contains(-v))
        continue;

      if (v > 0
       && vars_start_dec_.contains(v))
        continue;
    }

    trail_.resize(level_lims_[new_level]);
    level_lims_.resize(new_level);
  }

}


bool
RoomAllocator::cb_check_found_model (const std::vector<int> &model)
{
  std::cout << "checking found model" << std::endl;
  // true_norm_.clear();
  // true_start_.clear();
  
  /* checking found model */
#if 0
  for (int v : model)
    std::cout << v << std::endl;
#endif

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
    return ext_clause_[ext_idx_++];

  return 0;
}


int
RoomAllocator::cb_propagate ()
{
  /*
   * Try blocking out whole rooms first
   */
  for (RequestId request_id : unfinished_markers_) {
    RequestMarker &m = request_markers_.at(request_id);

    if (m.excluded_rooms_idx < m.excluded_rooms.size()) {
      RoomId excl_room_id =
        m.excluded_rooms.at(m.excluded_rooms_idx++);
      QrTuple prop_qr = {request_id, excl_room_id};
      int prop_lit = -vars_top_enc_.at(prop_qr);
      
      if (m.is_finished())
        unfinished_markers_.erase(request_id);

      std::cout << std::format("prop_lit: {}", pr_(-prop_lit)) << std::endl;
      return prop_lit;
    }

    if (m.start_date.has_value()
     && m.excluded_dates_idx < m.excluded_dates.size()) {
      // std::cout <<  "ayoo" << std::endl;
      
      Date date = m.excluded_dates.at(m.excluded_dates_idx);
      QrdTuple excl_qrd = {request_id, m.room_id, date};
      int excl_v = maybe_new_start_var_(excl_qrd);
      
      if (m.excluded_rooms_dated_idx >= m.excluded_rooms_dated.size()) {
        m.excluded_rooms_dated_idx = 0;
        ++m.excluded_dates_idx;
      }

      return -excl_v;
    }

    /* XXX: check dates? */
  }

  return 0;
}


int
RoomAllocator::cb_add_reason_clause_lit (int plit)
{
  if (! reason_active_ ) {
    if (plit < 0 && vars_top_dec_.contains(-plit)) {
      /* QR_{x,y} => -QR_{x, y'} */
      QrTuple qr = vars_top_dec_.at(-plit);
      const RequestMarker &marker = request_markers_.at(qr.request_id);

      QrTuple reason_qr = {qr.request_id, marker.room_id};
      int reason_v = vars_top_enc_.at(reason_qr);

      std::cout <<
        std::format("new reason clause: {} => -{}",
          pr_(reason_v), pr_(-plit))
        << std::endl;
      reason_clause_ = {-reason_v, plit};
    } else if (plit < 0 && vars_start_dec_.contains(-plit)) {
      QrdTuple qrd = vars_start_dec_.at(-plit);

      for (auto it_marker : request_markers_) {
        const RequestMarker &m = it_marker.second;
        
        if (m.room_id != qrd.room_id)
          continue;

        if (! m.start_date.has_value() )
          continue;

        if (qrd.date < m.start_date.value()
         || qrd.date > m.end_date)
          continue; /* XXX: can this even happen?? */

        if (m.request_id == qrd.request_id) {
          /* ... */
          break;
        } else if (m.request_id != qrd.request_id) {
          QrdTuple reason_qrd = {m.request_id, qrd.room_id, qrd.date};
          int qrdsv = maybe_new_start_var_(reason_qrd);
          reason_clause_ = {-qrdsv, plit};
          break;
        }
      }

    } else if (plit < 0 && vars_norm_dec_.contains(-plit)) {
      QrdTuple qrd = vars_norm_dec_.at(-plit);
      /* XXX: shouldn't even happen */
    }

    reason_idx_ = 0;
    reason_active_ = true;
  }

  if (reason_idx_ < reason_clause_.size())
    return reason_clause_.at(reason_idx_++);

  reason_active_ = false;
  return 0;
}


int
RoomAllocator::cb_decide ()
{
  return 0;
}


/*
 * Private
 */

void
RoomAllocator::register_start_ ()
{
  std::map<RoomId, std::vector<int>> room_var_lists;
  
  for (auto it_request : requests_) {
    RequestId request_id = it_request.first;
    const Request &request = it_request.second;

    std::vector<int> request_top_vars;
    std::set<RoomId> &valid_rooms = valid_rooms_[request_id];

    for (auto it_room : rooms_) {
      RoomId room_id = it_room.first;
      const Room &room = it_room.second;

      if (room.capacity < request.num_people)
        continue;

      valid_rooms.insert(room_id);
      valid_requests_[room_id].insert(request_id);

      QrTuple qr = {request_id, room_id};
      int qrv = new_top_var_(qr);
      request_top_vars.push_back(qrv);

      QrdTuple qrd = {request_id, room_id, 0};
      int qrdsv = maybe_new_start_var_(qrd);
      int qrdv  = maybe_new_norm_var_(qrd);
      room_var_lists[room_id].push_back(qrdv);

      /* QRDS_{x,y,d} => QRD_{x,y,d} */
      slv_.add(-qrdsv);
      slv_.add(qrdv);
      slv_.add(0);

      /* -QRD_{x,y,d} => -QRDS_{x,y,d} */
      slv_.add(qrdv);
      slv_.add(-qrdsv);
      slv_.add(0);

      /* QRDS_{x,y,d} => QR_{x,y} */
      slv_.add(-qrdsv);
      slv_.add(qrv);
      slv_.add(0);
    }

    for (int v : request_top_vars)
      slv_.add(v);
    slv_.add(0);
  }

  for (auto it_rv : room_var_lists) {
    const std::vector<int> &room_vars = it_rv.second;

    for (int v : room_vars)
      slv_.add(v);
    slv_.add(0);
  }
}


void
RoomAllocator::flush_observed_ ()
{
  for (int v : pending_observed_)
    slv_.add_observed_var(v);

  pending_observed_.clear();
}


int
RoomAllocator::new_top_var_ (RoomAllocator::QrTuple qr)
{
  int v = ++var_counter_;

  vars_top_enc_[qr] = v;
  vars_top_dec_[v]  = qr;
  pending_observed_.push_back(v);
  
  return v;
}


int
RoomAllocator::maybe_new_norm_var_ (RoomAllocator::QrdTuple qrd)
{
  if (vars_norm_enc_.contains(qrd))
    return vars_norm_enc_.at(qrd);
  
  int v = ++var_counter_;

  vars_norm_enc_[qrd] = v;
  vars_norm_dec_[v]   = qrd;
  pending_observed_.push_back(v);

  return v;
}


int
RoomAllocator::maybe_new_start_var_ (RoomAllocator::QrdTuple qrd)
{
  if (vars_start_enc_.contains(qrd))
    return vars_start_enc_.at(qrd);

  int v = ++var_counter_;

  vars_start_enc_[qrd] = v;
  vars_start_dec_[v]   = qrd;
  pending_observed_.push_back(v);

  return v;
}


/*
 * Debug
 */
std::string
RoomAllocator::pr_ (int v)
const
{
  std::string sgn = "+";
  if (v < 0) {
    v = -v;
    sgn = "-";
  }
  
  if (vars_top_dec_.contains(v)) {
    QrTuple qr = vars_top_dec_.at(v);
    return std::format("{}({} {})", sgn, qr.request_id, qr.room_id);
  }

  if (vars_norm_dec_.contains(v)) {
    QrdTuple qrd = vars_norm_dec_.at(v);
    return std::format("{}({} {} {})",
     sgn, qrd.request_id, qrd.room_id, qrd.date);
  }

  if (vars_start_dec_.contains(v)) {
    QrdTuple qrd = vars_start_dec_.at(v);
    return std::format("{}({} {} {})",
     sgn, qrd.request_id, qrd.room_id, qrd.date);
  }

  return std::format("ERROR: {}", v);
}


RoomAllocator::RequestMarker &
RoomAllocator::notify_marker_ (RequestId request_id,
                               RoomId room_id)
{
  if (request_markers_.contains(request_id))
    return request_markers_.at(request_id);
  
  RequestMarker marker;
  marker.request_id = request_id;
  marker.room_id = room_id;

  std::cout << "Request ID: " << request_id << std::endl;
  for (RoomId excl_room_id : valid_rooms_.at(request_id)) {
    if (excl_room_id == room_id)
      continue;
    
    marker.excluded_rooms.push_back(excl_room_id);
    std::cout << "excluded: " << excl_room_id << std::endl;
  }

  unfinished_markers_.insert(request_id);
  return (request_markers_[request_id] = std::move(marker));
}


void
RoomAllocator::add_dates_to_marker_ (RequestMarker &m,
                                     Date start_date,
                                     int length)
{
  m.start_date = start_date;
  m.end_date = start_date + length - 1;
  
  for (Date date = start_date; date < m.end_date; ++date)
    m.excluded_dates.push_back(date);

  for (RoomId excl_room_id : valid_rooms_.at(m.request_id)) {
    if (excl_room_id == m.room_id)
      continue;

    m.excluded_rooms_dated.push_back(m.room_id);
    m.excluded_dates_idx = 0;
    m.excluded_rooms_dated_idx = 0;
  }
}


static const std::vector<Room> sample_rooms = {
  {1, 20},
  {2, 35},
  {3, 40},
  {4, 16},
};

static const std::vector<Request> sample_requests = {
  {1, 20, 3},
  {2, 20, 3},
  {3, 40, 10},
  {4, 30, 5},
};

static const int sample_days = 10;


int
main ([[maybe_unused]] int argc,
      [[maybe_unused]] char **argv)
{
  RoomAllocator room_allocator(sample_rooms, sample_requests, sample_days);
  int rc = room_allocator.run();

  if (rc != 0)
    return rc;

  std::vector<Decision> decisions = room_allocator.decode();

  for (const Decision &d : decisions) {
    std::cout << std::format("{} {} {} {}",
      d.request_id, d.room_id, d.start_date, d.end_date)
      << std::endl;
  }
  
  std::cout << "sat" << std::endl;
  return 0;
}
