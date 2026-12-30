/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2005, 2006 StatPro Italia srl
 Copyright (C) 2005 Charles Whitmore
 Copyright (C) 2007, 2008, 2009, 2010, 2011, 2012 Ferdinando Ametrano
 Copyright (C) 2008 Toyin Akin

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/cashflows/cashflows.hpp>
#include <ql/cashflows/coupon.hpp>
#include <ql/cashflows/couponpricer.hpp>
#include <ql/cashflows/fixedratecoupon.hpp>
#include <ql/math/solvers1d/brent.hpp>
#include <ql/math/solvers1d/newtonsafe.hpp>
#include <ql/patterns/visitor.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/termstructures/yield/zerospreadedtermstructure.hpp>
#include <utility>

namespace QuantLib {

    // Date inspectors

    Date CashFlows::startDate(const Leg& leg) {
        QL_REQUIRE(!leg.empty(), "empty leg");

        Date d = Date::maxDate();
        for (const auto& i : leg) {
            ext::shared_ptr<Coupon> c = coupon_cast(i);
            if (c != nullptr)
                d = std::min(d, c->accrualStartDate());
            else
                d = std::min(d, i->date());
        }
        return d;
    }

    Date CashFlows::maturityDate(const Leg& leg) {
        QL_REQUIRE(!leg.empty(), "empty leg");

        Date d = Date::minDate();
        for (const auto& i : leg) {
            ext::shared_ptr<Coupon> c = coupon_cast(i);
            if (c != nullptr)
                d = std::max(d, c->accrualEndDate());
            else
                d = std::max(d, i->date());
        }
        return d;
    }

    bool CashFlows::isExpired(const Leg& leg,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate)
    {
        if (leg.empty())
            return true;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        for (Size i=leg.size(); i>0; --i)
            if (!leg[i-1]->hasOccurred(settlementDate,
                                       includeSettlementDateFlows))
                return false;
        return true;
    }

    Leg::const_reverse_iterator
    CashFlows::previousCashFlow(const Leg& leg,
                                const std::optional<bool>& includeSettlementDateFlows,
                                Date settlementDate) {
        if (leg.empty())
            return leg.rend();

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        Leg::const_reverse_iterator i;
        for (i = leg.rbegin(); i<leg.rend(); ++i) {
            if ( (*i)->hasOccurred(settlementDate, includeSettlementDateFlows) )
                return i;
        }
        return leg.rend();
    }

    Leg::const_iterator
    CashFlows::nextCashFlow(const Leg& leg,
                            const std::optional<bool>& includeSettlementDateFlows,
                            Date settlementDate) {
        if (leg.empty())
            return leg.end();

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        Leg::const_iterator i;
        for (i = leg.begin(); i<leg.end(); ++i) {
            if ( ! (*i)->hasOccurred(settlementDate, includeSettlementDateFlows) )
                return i;
        }
        return leg.end();
    }

    Date CashFlows::previousCashFlowDate(const Leg& leg,
                                         const std::optional<bool>& includeSettlementDateFlows,
                                         Date settlementDate) {
        Leg::const_reverse_iterator cf;
        cf = previousCashFlow(leg, includeSettlementDateFlows, settlementDate);

        if (cf==leg.rend())
            return {};

        return (*cf)->date();
    }

    Date CashFlows::nextCashFlowDate(const Leg& leg,
                                     const std::optional<bool>& includeSettlementDateFlows,
                                     Date settlementDate) {
        Leg::const_iterator cf;
        cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);

        if (cf==leg.end())
            return {};

        return (*cf)->date();
    }

    Real CashFlows::previousCashFlowAmount(const Leg& leg,
                                           const std::optional<bool>& includeSettlementDateFlows,
                                           Date settlementDate) {
        Leg::const_reverse_iterator cf;
        cf = previousCashFlow(leg, includeSettlementDateFlows, settlementDate);

        if (cf==leg.rend())
            return Real();

        Date paymentDate = (*cf)->date();
        Real result = 0.0;
        for (; cf<leg.rend() && (*cf)->date()==paymentDate; ++cf)
            result += (*cf)->amount();
        return result;
    }

    Real CashFlows::nextCashFlowAmount(const Leg& leg,
                                       const std::optional<bool>& includeSettlementDateFlows,
                                       Date settlementDate) {
        Leg::const_iterator cf;
        cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);

        if (cf==leg.end())
            return Real();

        Date paymentDate = (*cf)->date();
        Real result = 0.0;
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf)
            result += (*cf)->amount();
        return result;
    }

    // Coupon utility functions
    namespace {

        template<typename Iter>
        Rate aggregateRate(Iter first,
                           const Iter& last) {
            if (first==last) return 0.0;

            Date paymentDate = (*first)->date();
            bool firstCouponFound = false;
            Real nominal = 0.0;
            Time accrualPeriod = 0.0;
            DayCounter dc;
            Rate result = 0.0;
            for (; first<last && (*first)->date()==paymentDate; ++first) {
                ext::shared_ptr<Coupon> cp = coupon_cast(*first);
                if (cp) {
                    if (firstCouponFound) {
                        QL_REQUIRE(nominal       == cp->nominal() &&
                                   accrualPeriod == cp->accrualPeriod() &&
                                   dc            == cp->dayCounter(),
                                   "cannot aggregate two different coupons on "
                                   << paymentDate);
                    } else {
                        firstCouponFound = true;
                        nominal = cp->nominal();
                        accrualPeriod = cp->accrualPeriod();
                        dc = cp->dayCounter();
                    }
                    result += cp->rate();
                }
            }
            QL_ENSURE(firstCouponFound,
                      "no coupon paid at cashflow date " << paymentDate);
            return result;
        }

    } // anonymous namespace ends here

    Rate CashFlows::previousCouponRate(const Leg& leg,
                                       const std::optional<bool>& includeSettlementDateFlows,
                                       Date settlementDate) {
        Leg::const_reverse_iterator cf;
        cf = previousCashFlow(leg, includeSettlementDateFlows, settlementDate);

        return aggregateRate(cf, leg.rend());
    }

    Rate CashFlows::nextCouponRate(const Leg& leg,
                                   const std::optional<bool>& includeSettlementDateFlows,
                                   Date settlementDate) {
        Leg::const_iterator cf;
        cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        return aggregateRate(cf, leg.end());
    }

    Real CashFlows::nominal(const Leg& leg,
                            const std::optional<bool>& includeSettlementDateFlows,
                            Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end()) return 0.0;

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->nominal();
        }
        return 0.0;
    }

    Date CashFlows::accrualStartDate(const Leg& leg,
                                     const std::optional<bool>& includeSettlementDateFlows,
                                     Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end())
            return {};

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->accrualStartDate();
        }
        return {};
    }

    Date CashFlows::accrualEndDate(const Leg& leg,
                                   const std::optional<bool>& includeSettlementDateFlows,
                                   Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end())
            return {};

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->accrualEndDate();
        }
        return {};
    }

    Date CashFlows::referencePeriodStart(const Leg& leg,
                                         const std::optional<bool>& includeSettlementDateFlows,
                                         Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end())
            return {};

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->referencePeriodStart();
        }
        return {};
    }

    Date CashFlows::referencePeriodEnd(const Leg& leg,
                                       const std::optional<bool>& includeSettlementDateFlows,
                                       Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end())
            return {};

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->referencePeriodEnd();
        }
        return {};
    }

    Time CashFlows::accrualPeriod(const Leg& leg,
                                  const std::optional<bool>& includeSettlementDateFlows,
                                  Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end()) return 0;

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->accrualPeriod();
        }
        return 0;
    }

    Date::serial_type CashFlows::accrualDays(const Leg& leg,
                                             const std::optional<bool>& includeSettlementDateFlows,
                                             Date settlementDate) {
        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end()) return 0;

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->accrualDays();
        }
        return 0;
    }

    Time CashFlows::accruedPeriod(const Leg& leg,
                                  const std::optional<bool>& includeSettlementDateFlows,
                                  Date settlementDate) {
        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end()) return 0;

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->accruedPeriod(settlementDate);
        }
        return 0;
    }

    Date::serial_type CashFlows::accruedDays(const Leg& leg,
                                             const std::optional<bool>& includeSettlementDateFlows,
                                             Date settlementDate) {
        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end()) return 0;

        Date paymentDate = (*cf)->date();
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                return cp->accruedDays(settlementDate);
        }
        return 0;
    }

    Real CashFlows::accruedAmount(const Leg& leg,
                                  const std::optional<bool>& includeSettlementDateFlows,
                                  Date settlementDate) {
        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        auto cf = nextCashFlow(leg, includeSettlementDateFlows, settlementDate);
        if (cf==leg.end()) return 0.0;

        Date paymentDate = (*cf)->date();
        Real result = 0.0;
        for (; cf<leg.end() && (*cf)->date()==paymentDate; ++cf) {
            ext::shared_ptr<Coupon> cp = coupon_cast(*cf);
            if (cp != nullptr)
                result += cp->accruedAmount(settlementDate);
        }
        return result;
    }

    // YieldTermStructure utility functions
    namespace {

        class BPSCalculator {
          public:
            explicit BPSCalculator(const YieldTermStructure& discountCurve)
            : discountCurve_(discountCurve) {}
            void operator()(const ext::shared_ptr<CashFlow>& c) {
                if (auto cpn = coupon_cast(c))
                    bps_ +=
                        cpn->nominal() * cpn->accrualPeriod() * discountCurve_.discount(c->date());
                else
                    nonSensNPV_ += c->amount() * discountCurve_.discount(c->date());
            }
            Real bps() const { return bps_; }
            Real nonSensNPV() const { return nonSensNPV_; }

          private:
            const YieldTermStructure& discountCurve_;
            Real bps_ = 0.0, nonSensNPV_ = 0.0;
        };

        const Spread basisPoint_ = 1.0e-4;
    } // anonymous namespace ends here

    Real CashFlows::npv(const Leg& leg,
                        const YieldTermStructure& discountCurve,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {

        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Real totalNPV = 0.0;
        for (const auto& i : leg) {
            if (!i->hasOccurred(settlementDate, includeSettlementDateFlows) &&
                !i->tradingExCoupon(settlementDate))
                totalNPV += i->amount() * discountCurve.discount(i->date());
        }

        return totalNPV/discountCurve.discount(npvDate);
    }

    Real CashFlows::bps(const Leg& leg,
                        const YieldTermStructure& discountCurve,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {
        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        BPSCalculator calc(discountCurve);
        for (const auto& i : leg) {
            if (!i->hasOccurred(settlementDate, includeSettlementDateFlows) &&
                !i->tradingExCoupon(settlementDate))
                calc(i);
        }
        return basisPoint_ * calc.bps() / discountCurve.discount(npvDate);
    }

    std::pair<Real, Real> CashFlows::npvbps(const Leg& leg,
                                            const YieldTermStructure& discountCurve,
                                            const std::optional<bool>& includeSettlementDateFlows,
                                            Date settlementDate,
                                            Date npvDate) {
        Real npv = 0.0;
        Real bps = 0.0;

        if (leg.empty()) {
            return { npv, bps };
        }

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        for (const auto& i : leg) {
            CashFlow& cf = *i;
            if (!cf.hasOccurred(settlementDate,
                                includeSettlementDateFlows) &&
                !cf.tradingExCoupon(settlementDate)) {
                ext::shared_ptr<Coupon> cp = coupon_cast(i);
                Real df = discountCurve.discount(cf.date());
                npv += cf.amount() * df;
                if (cp != nullptr)
                    bps += cp->nominal() * cp->accrualPeriod() * df;
            }
        }
        DiscountFactor d = discountCurve.discount(npvDate);
        npv /= d;
        bps = basisPoint_ * bps / d;

        return { npv, bps };
    }

    Rate CashFlows::atmRate(const Leg& leg,
                            const YieldTermStructure& discountCurve,
                            const std::optional<bool>& includeSettlementDateFlows,
                            Date settlementDate,
                            Date npvDate,
                            Real targetNpv) {
        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Real npv = 0.0;
        BPSCalculator calc(discountCurve);
        for (const auto& i : leg) {
            if (!i->hasOccurred(settlementDate, includeSettlementDateFlows) &&
                !i->tradingExCoupon(settlementDate)) {
                npv += i->amount() * discountCurve.discount(i->date());
                calc(i);
            }
        }

        if (targetNpv==Null<Real>()) {
            targetNpv = npv - calc.nonSensNPV();
        } else {
            targetNpv *= discountCurve.discount(npvDate);
            targetNpv -= calc.nonSensNPV();
        }

        if (targetNpv==0.0)
            return 0.0;

        Real bps = calc.bps();
        QL_REQUIRE(bps!=0.0, "null bps: impossible atm rate");

        return targetNpv/bps;
    }

    Rate CashFlows::impliedFixedRate(const Leg& leg,
                                     const YieldTermStructure& discountCurve,
                                     const std::optional<bool>& includeSettlementDateFlows,
                                     Date settlementDate,
                                     Date npvDate,
                                     Real targetNpv,
                                     Real accuracy,
                                     Size maxIterations) {
        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Real npv = 0.0;
        BPSCalculator calc(discountCurve);
        std::vector<ext::shared_ptr<FixedRateCoupon>> coupons;
        std::vector<DiscountFactor> discounts;
        bool allSimple = true;
        // the rate must keep (1 + r/f) positive for every compounded coupon
        Real lowerBound = Null<Real>();
        for (const auto& i : leg) {
            if (!i->hasOccurred(settlementDate, includeSettlementDateFlows) &&
                !i->tradingExCoupon(settlementDate)) {
                auto coupon = ext::dynamic_pointer_cast<FixedRateCoupon>(i);
                QL_REQUIRE(coupon != nullptr || coupon_cast(i) == nullptr,
                           "fixed-rate coupons required to calculate the implied fixed rate");
                DiscountFactor discount = discountCurve.discount(i->date());
                npv += i->amount() * discount;
                calc(i);
                if (coupon != nullptr) {
                    coupons.push_back(coupon);
                    discounts.push_back(discount);
                    Compounding compounding = coupon->interestRate().compounding();
                    if (compounding != Simple)
                        allSimple = false;
                    if (compounding != Simple && compounding != Continuous) {
                        Real bound = -Real(int(coupon->interestRate().frequency()));
                        lowerBound =
                            lowerBound == Null<Real>() ? bound : std::max<Real>(lowerBound, bound);
                    }
                }
            }
        }

        if (targetNpv == Null<Real>()) {
            targetNpv = npv - calc.nonSensNPV();
        } else {
            targetNpv *= discountCurve.discount(npvDate);
            targetNpv -= calc.nonSensNPV();
        }

        // a null rate gives null coupons whatever the compounding
        if (targetNpv == 0.0)
            return 0.0;

        Real bps = calc.bps();
        QL_REQUIRE(bps != 0.0, "null bps: impossible implied fixed rate");

        // exact for simple interest, a starting guess otherwise
        Rate linearRate = targetNpv / bps;
        if (allSimple)
            return linearRate;

        auto error = [&](Rate r) -> Real {
            Real result = 0.0;
            for (Size i = 0; i < coupons.size(); ++i) {
                // same calculation as in FixedRateCoupon::amount(),
                // before any rounding of the amount
                const InterestRate& couponRate = coupons[i]->interestRate();
                InterestRate rate(r, couponRate.dayCounter(), couponRate.compounding(),
                                  couponRate.frequency());
                Real compound = rate.compoundFactor(
                    coupons[i]->accrualStartDate(), coupons[i]->accrualEndDate(),
                    coupons[i]->referencePeriodStart(), coupons[i]->referencePeriodEnd());
                result += coupons[i]->nominal() * (compound - 1.0) * discounts[i];
            }
            return result - targetNpv;
        };

        Brent solver;
        solver.setMaxEvaluations(maxIterations);
        Rate guess = linearRate;
        if (lowerBound != Null<Real>()) {
            solver.setLowerBound(lowerBound);
            guess = std::max<Real>(guess, 0.5 * lowerBound);
        }
        return solver.solve(error, accuracy, guess, 0.001);
    }

    // IRR utility functions
    namespace {

        template <class T>
        Integer sign(T x) {
            static T zero = T();
            if (x == zero)
                return 0;
            else if (x > zero)
                return 1;
            else
                return -1;
        }

        // helper fucntion used to calculate Time-To-Discount for each stage when calculating discount factor stepwisely
        Time getStepwiseDiscountTime(const ext::shared_ptr<QuantLib::CashFlow>& cashFlow,
                                     const DayCounter& dc,
                                     Date npvDate,
                                     Date lastDate) {
            Date cashFlowDate = cashFlow->date();
            Date refStartDate, refEndDate;
            ext::shared_ptr<Coupon> coupon =
                    coupon_cast(cashFlow);
            if (coupon != nullptr) {
                refStartDate = coupon->referencePeriodStart();
                refEndDate = coupon->referencePeriodEnd();
            } else {
                if (lastDate == npvDate) {
                    // we don't have a previous coupon date,
                    // so we fake it
                    refStartDate = cashFlowDate - 1*Years;
                } else  {
                    refStartDate = lastDate;
                }
                refEndDate = cashFlowDate;
            }

            if ((coupon != nullptr) && lastDate != coupon->accrualStartDate()) {
                Time couponPeriod = dc.yearFraction(coupon->accrualStartDate(),
                                                cashFlowDate, refStartDate, refEndDate);
                Time accruedPeriod = dc.yearFraction(coupon->accrualStartDate(),
                                                lastDate, refStartDate, refEndDate);
                return couponPeriod - accruedPeriod;
            } else {
                return dc.yearFraction(lastDate, cashFlowDate,
                                       refStartDate, refEndDate);
            }
        }

        std::pair<InterestRate, InterestRate> stepwiseYields(const InterestRate& y) {
            static auto clone = [](const InterestRate& y, Compounding c) {
                return InterestRate(y.rate(), y.dayCounter(), c, y.frequency());
            };

            // we return the yield to be used in the normal case and,
            // if any, the one to be used in the exceptional case.
            switch (y.compounding()) {
              case SimpleThenCompounded:
              case CompoundedThenSimple:
                return { clone(y, Compounded), clone(y, Simple) };
              default:
                return { y, y };
            }
        }

        InterestRate choose(const InterestRate& main,
                            const InterestRate& exception,
                            Compounding compounding,
                            bool inFirstPeriod,
                            const Date& cashFlowDate,
                            const Date& finalCashFlowDate) {
            // The exceptions are positional: the first interval is
            // simple for SimpleThenCompounded and the final interval is
            // simple for CompoundedThenSimple.
            switch (compounding) {
              case SimpleThenCompounded:
                return inFirstPeriod ? exception : main;
              case CompoundedThenSimple:
                return cashFlowDate == finalCashFlowDate ? exception : main;
              default:
                return main;
            }
        }
        
        struct CashFlowResults {
            Real npv = 0.0;
            Real firstDerivative = 0.0;
            Real secondDerivative = 0.0;
            Real weightedTime = 0.0;
        };

        CashFlowResults cashFlowResults(const Leg& leg,
                                        const InterestRate& yield,
                                        const std::optional<bool>& includeSettlementDateFlows,
                                        const Date& settlementDate,
                                        const Date& npvDate,
                                        const bool computeFirstDerivative,
                                        const bool computeSecondDerivative,
                                        const bool computeWeightedTime) {

            CashFlowResults results;
            DiscountFactor discount = 1.0;
            Real firstDerivative = 0.0;
            Real secondDerivative = 0.0;
            Time t = 0.0;
            Date lastDate = npvDate;
            const DayCounter& dc = yield.dayCounter();
            bool inFirstPeriod = true;
            Real previousDiscount = 1.0;
            Real previousFirstDerivative = 0.0;
            Real previousSecondDerivative = 0.0;
            Real thisDiscount = 1.0;
            Real thisFirstDerivative = 0.0;
            Real thisSecondDerivative = 0.0;

            auto [y_main, y_exception] = stepwiseYields(yield);

            for (const auto& cashFlow : leg) {
                if (cashFlow->hasOccurred(settlementDate, includeSettlementDateFlows))
                    continue;

                Real amount = cashFlow->amount();
                if (cashFlow->tradingExCoupon(settlementDate))
                    amount = 0.0;

                const Time dt = getStepwiseDiscountTime(cashFlow, dc, npvDate, lastDate);
                t += dt;

                previousDiscount = discount;
                if (computeFirstDerivative) {
                    previousFirstDerivative = firstDerivative;
                    if (computeSecondDerivative)
                        previousSecondDerivative = secondDerivative;
                }

                const InterestRate& y = choose(y_main, y_exception, yield.compounding(),
                                               inFirstPeriod, cashFlow->date(), leg.back()->date());

                thisDiscount = y.discountFactor(dt);
                discount = previousDiscount * thisDiscount;

                if (computeFirstDerivative) {
                    // Differentiate the product of this interval's discount
                    // factor and all preceding factors.
                    thisFirstDerivative = y.discountFactorFirstDerivative(dt);
                    firstDerivative = previousFirstDerivative * thisDiscount +
                                      previousDiscount * thisFirstDerivative;
                    results.firstDerivative += amount * firstDerivative;
                    if (computeSecondDerivative) {
                        thisSecondDerivative = y.discountFactorSecondDerivative(dt);
                        secondDerivative = previousSecondDerivative * thisDiscount +
                                           2.0 * previousFirstDerivative * thisFirstDerivative +
                                           previousDiscount * thisSecondDerivative;
                        results.secondDerivative += amount * secondDerivative;
                    }
                }

                results.npv += amount * discount;

                if (computeWeightedTime)
                    results.weightedTime += t * amount * discount;

                lastDate = cashFlow->date();
                inFirstPeriod = false;
            }

            return results;
        }

        Real simpleDuration(const Leg& leg,
                            const InterestRate& y,
                            const std::optional<bool>& includeSettlementDateFlows,
                            Date settlementDate,
                            Date npvDate) {
            if (leg.empty())
                return 0.0;

            if (settlementDate == Date())
                settlementDate = Settings::instance().evaluationDate();

            if (npvDate == Date())
                npvDate = settlementDate;

            const CashFlowResults results = cashFlowResults(
                leg, y, includeSettlementDateFlows, settlementDate, npvDate, false, false, true);
            if (results.npv == 0.0) // no cashflows
                return 0.0;
            return results.weightedTime / results.npv;
        }

        Real modifiedDuration(const Leg& leg,
                              const InterestRate& y,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate,
                              Date npvDate) {
            if (leg.empty())
                return 0.0;

            if (settlementDate == Date())
                settlementDate = Settings::instance().evaluationDate();

            if (npvDate == Date())
                npvDate = settlementDate;

            const CashFlowResults results = cashFlowResults(
                leg, y, includeSettlementDateFlows, settlementDate, npvDate, true, false, false);
            if (results.npv == 0.0) // no cashflows
                return 0.0;
            return -results.firstDerivative / results.npv;
        }

        Real macaulayDuration(const Leg& leg,
                              const InterestRate& y,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate,
                              Date npvDate) {

            QL_REQUIRE(y.compounding() == Compounded,
                       "compounded rate required");

            return (1.0+y.rate()/Integer(y.frequency())) *
                modifiedDuration(leg, y,
                                 includeSettlementDateFlows,
                                 settlementDate, npvDate);
        }

        struct CashFlowLater {
            bool operator()(const ext::shared_ptr<CashFlow> &c,
                            const ext::shared_ptr<CashFlow> &d) {
                return c->date() > d->date();
            }
        };

    } // anonymous namespace ends here

    CashFlows::IrrFinder::IrrFinder(const Leg& leg,
                                    Real npv,
                                    DayCounter dayCounter,
                                    Compounding comp,
                                    Frequency freq,
                                    const std::optional<bool>& includeSettlementDateFlows,
                                    Date settlementDate,
                                    Date npvDate)
    : leg_(leg), npv_(npv), dayCounter_(std::move(dayCounter)), compounding_(comp),
      frequency_(freq), includeSettlementDateFlows_(includeSettlementDateFlows),
      settlementDate_(settlementDate), npvDate_(npvDate) {

        if (settlementDate_ == Date())
            settlementDate_ = Settings::instance().evaluationDate();

        if (npvDate_ == Date())
            npvDate_ = settlementDate_;

        checkSign();
    }

    Real CashFlows::IrrFinder::operator()(Rate y) const {
        InterestRate yield(y, dayCounter_, compounding_, frequency_);
        Real NPV = CashFlows::npv(leg_, yield,
                                  includeSettlementDateFlows_,
                                  settlementDate_, npvDate_);
        return NPV - npv_;
    }

    Real CashFlows::IrrFinder::derivative(Rate y) const {
        InterestRate yield(y, dayCounter_, compounding_, frequency_);
        Real p = CashFlows::npv(leg_, yield, includeSettlementDateFlows_,
                                settlementDate_, npvDate_);
        return -modifiedDuration(leg_, yield,
                                includeSettlementDateFlows_,
                                settlementDate_, npvDate_) * p;
    }

    void CashFlows::IrrFinder::checkSign() const {
        // depending on the sign of the market price, check that cash
        // flows of the opposite sign have been specified (otherwise
        // IRR is nonsensical.)

        Integer lastSign = sign(Real(-npv_)),
                signChanges = 0;
        for (const auto& i : leg_) {
            if (!i->hasOccurred(settlementDate_, includeSettlementDateFlows_) &&
                !i->tradingExCoupon(settlementDate_)) {
                Integer thisSign = sign(i->amount());
                if (lastSign * thisSign < 0) // sign change
                    signChanges++;

                if (thisSign != 0)
                    lastSign = thisSign;
            }
        }
        QL_REQUIRE(signChanges > 0,
                   "the given cash flows cannot result in the given market "
                   "price due to their sign");

        /* The following is commented out due to the lack of a QL_WARN macro
        if (signChanges > 1) {    // Danger of non-unique solution
                                  // Check the aggregate cash flows (Norstrom)
            Real aggregateCashFlow = npv;
            signChanges = 0;
            for (Size i = 0; i < leg.size(); ++i) {
                Real nextAggregateCashFlow =
                    aggregateCashFlow + leg[i]->amount();

                if (aggregateCashFlow * nextAggregateCashFlow < 0.0)
                    signChanges++;

                aggregateCashFlow = nextAggregateCashFlow;
            }
            if (signChanges > 1)
                QL_WARN( "danger of non-unique solution");
        };
        */
    }

    Real CashFlows::npv(const Leg& leg,
                        const InterestRate& y,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {

        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

#ifdef QL_EXTRA_SAFETY_CHECKS
        QL_REQUIRE(std::adjacent_find(leg.begin(), leg.end(),
                                      CashFlowLater()) == leg.end(),
                   "cashflows must be sorted in ascending order w.r.t. their payment dates");
#endif

        Real npv = 0.0;
        DiscountFactor discount = 1.0;
        Date lastDate = npvDate;
        const DayCounter& dc = y.dayCounter();
        bool inFirstPeriod = true;

        auto [y_main, y_exception] = stepwiseYields(y);

        for (const auto& cashFlow : leg) {
            if (cashFlow->hasOccurred(settlementDate,
                                      includeSettlementDateFlows))
                continue;

            Real amount = cashFlow->amount();
            if (cashFlow->tradingExCoupon(settlementDate))
                amount = 0.0;

            const InterestRate& y_i = choose(y_main, y_exception, y.compounding(),
                                             inFirstPeriod, cashFlow->date(), leg.back()->date());

            const Time dt = getStepwiseDiscountTime(cashFlow, dc, npvDate, lastDate);
            discount *= y_i.discountFactor(dt);
            npv += amount * discount;

            lastDate = cashFlow->date();
            inFirstPeriod = false;
        }

        return npv;
    }

    Real CashFlows::npv(const Leg& leg,
                        Rate yield,
                        const DayCounter& dc,
                        Compounding comp,
                        Frequency freq,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {
        return npv(leg, InterestRate(yield, dc, comp, freq),
                   includeSettlementDateFlows,
                   settlementDate, npvDate);
    }

    Real CashFlows::bps(const Leg& leg,
                        const InterestRate& yield,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {

        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Real bps = 0.0;
        DiscountFactor discount = 1.0;
        Date lastDate = npvDate;
        const DayCounter& dc = yield.dayCounter();
        bool inFirstPeriod = true;

        auto [y_main, y_exception] = stepwiseYields(yield);

        for (const auto& cashFlow : leg) {
            if (cashFlow->hasOccurred(settlementDate, includeSettlementDateFlows))
                continue;

            const InterestRate& y_i = choose(y_main, y_exception, yield.compounding(),
                                             inFirstPeriod, cashFlow->date(), leg.back()->date());

            const Time dt = getStepwiseDiscountTime(cashFlow, dc, npvDate, lastDate);
            discount *= y_i.discountFactor(dt);

            const auto coupon = coupon_cast(cashFlow);
            if (coupon && !cashFlow->tradingExCoupon(settlementDate))
                bps += coupon->nominal() * coupon->accrualPeriod() * discount;

            lastDate = cashFlow->date();
            inFirstPeriod = false;
        }

        return basisPoint_ * bps;
    }

    Real CashFlows::bps(const Leg& leg,
                        Rate yield,
                        const DayCounter& dc,
                        Compounding comp,
                        Frequency freq,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {
        return bps(leg, InterestRate(yield, dc, comp, freq),
                   includeSettlementDateFlows,
                   settlementDate, npvDate);
    }

    Rate CashFlows::yield(const Leg& leg,
                          Real npv,
                          const DayCounter& dayCounter,
                          Compounding compounding,
                          Frequency frequency,
                          const std::optional<bool>& includeSettlementDateFlows,
                          Date settlementDate,
                          Date npvDate,
                          Real accuracy,
                          Size maxIterations,
                          Rate guess) {
        NewtonSafe solver;
        solver.setMaxEvaluations(maxIterations);
        return CashFlows::yield<NewtonSafe>(solver, leg, npv, dayCounter,
                                            compounding, frequency,
                                            includeSettlementDateFlows,
                                            settlementDate, npvDate,
                                            accuracy, guess);
    }


    Time CashFlows::duration(const Leg& leg,
                             const InterestRate& rate,
                             Duration::Type type,
                             const std::optional<bool>& includeSettlementDateFlows,
                             Date settlementDate,
                             Date npvDate) {

        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        switch (type) {
          case Duration::Simple:
            return simpleDuration(leg, rate,
                                  includeSettlementDateFlows,
                                  settlementDate, npvDate);
          case Duration::Modified:
            return modifiedDuration(leg, rate,
                                    includeSettlementDateFlows,
                                    settlementDate, npvDate);
          case Duration::Macaulay:
            return macaulayDuration(leg, rate,
                                    includeSettlementDateFlows,
                                    settlementDate, npvDate);
          default:
            QL_FAIL("unknown duration type");
        }
    }

    Time CashFlows::duration(const Leg& leg,
                             Rate yield,
                             const DayCounter& dc,
                             Compounding comp,
                             Frequency freq,
                             Duration::Type type,
                             const std::optional<bool>& includeSettlementDateFlows,
                             Date settlementDate,
                             Date npvDate) {
        return duration(leg, InterestRate(yield, dc, comp, freq),
                        type,
                        includeSettlementDateFlows,
                        settlementDate, npvDate);
    }

    Real CashFlows::convexity(const Leg& leg,
                              const InterestRate& y,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate,
                              Date npvDate) {
        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        const CashFlowResults results = cashFlowResults(leg, y, includeSettlementDateFlows,
                                                        settlementDate, npvDate, true, true, false);
        if (results.npv == 0.0)
            // no cashflows
            return 0.0;

        return results.secondDerivative / results.npv;
    }


    Real CashFlows::convexity(const Leg& leg,
                              Rate yield,
                              const DayCounter& dc,
                              Compounding comp,
                              Frequency freq,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate,
                              Date npvDate) {
        return convexity(leg, InterestRate(yield, dc, comp, freq),
                         includeSettlementDateFlows,
                         settlementDate, npvDate);
    }

    Real CashFlows::basisPointValue(const Leg& leg,
                                    const InterestRate& y,
                                    const std::optional<bool>& includeSettlementDateFlows,
                                    Date settlementDate,
                                    Date npvDate) {
        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Real npv = CashFlows::npv(leg, y,
                                  includeSettlementDateFlows,
                                  settlementDate, npvDate);
        Real modifiedDuration = CashFlows::duration(leg, y,
                                                    Duration::Modified,
                                                    includeSettlementDateFlows,
                                                    settlementDate, npvDate);
        Real convexity = CashFlows::convexity(leg, y,
                                              includeSettlementDateFlows,
                                              settlementDate, npvDate);
        Real delta = -modifiedDuration*npv;
        Real gamma = convexity*npv;

        Real shift = 0.0001;
        delta *= shift;
        gamma *= shift*shift;

        return delta + 0.5*gamma;
    }

    Real CashFlows::basisPointValue(const Leg& leg,
                                    Rate yield,
                                    const DayCounter& dc,
                                    Compounding comp,
                                    Frequency freq,
                                    const std::optional<bool>& includeSettlementDateFlows,
                                    Date settlementDate,
                                    Date npvDate) {
        return basisPointValue(leg, InterestRate(yield, dc, comp, freq),
                               includeSettlementDateFlows,
                               settlementDate, npvDate);
    }

    Real CashFlows::yieldValueBasisPoint(const Leg& leg,
                                         const InterestRate& y,
                                         const std::optional<bool>& includeSettlementDateFlows,
                                         Date settlementDate,
                                         Date npvDate) {
        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Real npv = CashFlows::npv(leg, y,
                                  includeSettlementDateFlows,
                                  settlementDate, npvDate);
        Real modifiedDuration = CashFlows::duration(leg, y,
                                                    Duration::Modified,
                                                    includeSettlementDateFlows,
                                                    settlementDate, npvDate);

        Real shift = 0.01;
        return (1.0/(-npv*modifiedDuration))*shift;
    }

    Real CashFlows::yieldValueBasisPoint(const Leg& leg,
                                         Rate yield,
                                         const DayCounter& dc,
                                         Compounding comp,
                                         Frequency freq,
                                         const std::optional<bool>& includeSettlementDateFlows,
                                         Date settlementDate,
                                         Date npvDate) {
        return yieldValueBasisPoint(leg, InterestRate(yield, dc, comp, freq),
                                    includeSettlementDateFlows,
                                    settlementDate, npvDate);
    }

    // Z-spread utility functions
    Real CashFlows::npv(const Leg& leg,
                        const ext::shared_ptr<YieldTermStructure>& discountCurve,
                        Spread zSpread,
                        Compounding comp,
                        Frequency freq,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {

        if (leg.empty())
            return 0.0;

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        Handle<YieldTermStructure> discountCurveHandle(discountCurve);
        Handle<Quote> zSpreadQuoteHandle(ext::shared_ptr<Quote>(new
            SimpleQuote(zSpread)));

        ZeroSpreadedTermStructure spreadedCurve(discountCurveHandle,
                                                zSpreadQuoteHandle,
                                                comp, freq);

        return npv(leg, spreadedCurve,
                   includeSettlementDateFlows,
                   settlementDate, npvDate);
    }

    Real CashFlows::npv(const Leg& leg,
                        const ext::shared_ptr<YieldTermStructure>& discountCurve,
                        Spread zSpread,
                        const DayCounter&,
                        Compounding comp,
                        Frequency freq,
                        const std::optional<bool>& includeSettlementDateFlows,
                        Date settlementDate,
                        Date npvDate) {
        return CashFlows::npv(leg, discountCurve, zSpread, comp, freq,
                              includeSettlementDateFlows, settlementDate, npvDate);
    }

    Spread CashFlows::zSpread(const Leg& leg,
                              Real npv,
                              const ext::shared_ptr<YieldTermStructure>& discount,
                              Compounding compounding,
                              Frequency frequency,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate,
                              Date npvDate,
                              Real accuracy,
                              Size maxIterations,
                              Rate guess) {

        if (settlementDate == Date())
            settlementDate = Settings::instance().evaluationDate();

        if (npvDate == Date())
            npvDate = settlementDate;

        auto zSpreadQuote = ext::make_shared<SimpleQuote>();
        ZeroSpreadedTermStructure spreadedCurve(Handle<YieldTermStructure>(discount),
                                                Handle<Quote>(zSpreadQuote),
                                                compounding,
                                                frequency);
        auto objFunction = [&](Rate zSpread) -> Real {
            zSpreadQuote->setValue(zSpread);
            Real NPV = CashFlows::npv(leg, spreadedCurve,
                                      includeSettlementDateFlows,
                                      settlementDate, npvDate);
            return npv - NPV;
        };

        Brent solver;
        solver.setMaxEvaluations(maxIterations);
        Real step = 0.01;
        return solver.solve(objFunction, accuracy, guess, step);
    }

    Spread CashFlows::zSpread(const Leg& leg,
                              Real npv,
                              const ext::shared_ptr<YieldTermStructure>& discount,
                              const DayCounter&,
                              Compounding compounding,
                              Frequency frequency,
                              const std::optional<bool>& includeSettlementDateFlows,
                              Date settlementDate,
                              Date npvDate,
                              Real accuracy,
                              Size maxIterations,
                              Rate guess) {
        return CashFlows::zSpread(leg, npv, discount, compounding, frequency,
                                  includeSettlementDateFlows, settlementDate, npvDate,
                                  accuracy, maxIterations, guess);
    }

}
